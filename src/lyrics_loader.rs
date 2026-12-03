use crate::lyrics_service::fetch_lyrics;
use crate::models::{Cancel, LyricsResult, Track};
use std::collections::{HashMap, VecDeque};
use std::sync::atomic::Ordering;
use std::sync::{Arc, Condvar, Mutex, MutexGuard};
use std::thread::{self, JoinHandle};

pub type Fetch = dyn Fn(&Track, &Cancel) -> Result<LyricsResult, String> + Send + Sync + 'static;

struct Shared {
    state: Mutex<State>,
    condition: Condvar,
    fetch: Arc<Fetch>,
}

struct State {
    cache_size: usize,
    closed: bool,
    pending: Option<Track>,
    active: Option<Cancel>,
    result: Option<(String, LyricsResult)>,
    order: VecDeque<String>,
    cache: HashMap<String, LyricsResult>,
}

impl State {
    fn new(cache_size: usize) -> Self {
        Self {
            cache_size,
            closed: false,
            pending: None,
            active: None,
            result: None,
            order: VecDeque::new(),
            cache: HashMap::new(),
        }
    }
}

/// Owns one lyrics worker. Dropping the loader cancels outstanding work and
/// joins the thread, so no worker can outlive application state.
pub struct LyricsLoader {
    shared: Arc<Shared>,
    worker: Option<JoinHandle<()>>,
}

impl LyricsLoader {
    pub fn new(cache_size: usize) -> Self {
        Self::with_fetch(cache_size, |track, cancel| {
            Ok(fetch_lyrics(track, Some(cancel)))
        })
    }

    pub fn with_fetch<F>(cache_size: usize, fetch: F) -> Self
    where
        F: Fn(&Track, &Cancel) -> Result<LyricsResult, String> + Send + Sync + 'static,
    {
        let shared = Arc::new(Shared {
            state: Mutex::new(State::new(cache_size)),
            condition: Condvar::new(),
            fetch: Arc::new(fetch),
        });
        let worker_shared = Arc::clone(&shared);
        let worker = thread::spawn(move || worker_loop(worker_shared));
        Self {
            shared,
            worker: Some(worker),
        }
    }

    pub fn request(&self, track: &Track) {
        let key = track.lyrics_key();
        let mut state = lock(&self.shared.state);
        if state.closed {
            return;
        }
        if let Some(active) = &state.active {
            active.store(true, Ordering::Relaxed);
        }
        state.pending = None;
        state.result = None;
        if let Some(cached) = state.cache.get(&key).cloned() {
            state.order.retain(|item| item != &key);
            state.order.push_back(key.clone());
            state.result = Some((key, cached));
            return;
        }
        state.active = Some(Arc::new(std::sync::atomic::AtomicBool::new(false)));
        state.pending = Some(track.clone());
        self.shared.condition.notify_one();
    }

    pub fn poll(&self, track: &Track) -> Option<LyricsResult> {
        let key = track.lyrics_key();
        let mut state = lock(&self.shared.state);
        if state
            .result
            .as_ref()
            .is_none_or(|(result_key, _)| result_key != &key)
        {
            return None;
        }
        state.result.take().map(|(_, result)| result)
    }

    pub fn close(&mut self) {
        {
            let mut state = lock(&self.shared.state);
            state.closed = true;
            state.pending = None;
            if let Some(active) = &state.active {
                active.store(true, Ordering::Relaxed);
            }
        }
        self.shared.condition.notify_one();
        if let Some(worker) = self.worker.take() {
            let _ = worker.join();
        }
    }
}

impl Default for LyricsLoader {
    fn default() -> Self {
        Self::new(64)
    }
}

impl Drop for LyricsLoader {
    fn drop(&mut self) {
        self.close();
    }
}

fn lock<T>(mutex: &Mutex<T>) -> MutexGuard<'_, T> {
    mutex
        .lock()
        .unwrap_or_else(std::sync::PoisonError::into_inner)
}

fn worker_loop(shared: Arc<Shared>) {
    loop {
        let (track, cancel) = {
            let mut state = lock(&shared.state);
            loop {
                if state.closed {
                    return;
                }
                if state.pending.is_some() {
                    break;
                }
                state = shared
                    .condition
                    .wait(state)
                    .unwrap_or_else(std::sync::PoisonError::into_inner);
            }
            let track = state.pending.take().expect("pending track");
            let cancel = state.active.clone().expect("active cancellation token");
            (track, cancel)
        };

        let fetched = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
            (shared.fetch)(&track, &cancel)
        }));
        let mut result = match fetched {
            Ok(Ok(result)) => result,
            Ok(Err(error)) => LyricsResult {
                message: format!("Could not load lyrics: {error}"),
                ..LyricsResult::default()
            },
            Err(_) => LyricsResult {
                message: "Could not load lyrics.".to_owned(),
                ..LyricsResult::default()
            },
        };

        let mut state = lock(&shared.state);
        if state.closed {
            return;
        }
        if cancel.load(Ordering::Relaxed) {
            continue;
        }
        let key = track.lyrics_key();
        if result.has_lyrics() && state.cache_size > 0 {
            state.order.retain(|item| item != &key);
            state.order.push_back(key.clone());
            state.cache.insert(key.clone(), result.clone());
            while state.cache.len() > state.cache_size {
                if let Some(oldest) = state.order.pop_front() {
                    state.cache.remove(&oldest);
                }
            }
        }
        state.result = Some((key, std::mem::take(&mut result)));
    }
}
