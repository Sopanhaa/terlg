use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::sync::{Arc, Condvar, Mutex};
use std::thread;
use std::time::Duration;
use terminal_lyrics::lyrics_loader::LyricsLoader;
use terminal_lyrics::models::{LyricsResult, TimedLine, Track, monotonic_seconds};

fn track(title: &str, duration: f64) -> Track {
    Track {
        title: title.into(),
        artist: "Artist".into(),
        player: "player".into(),
        duration,
        ..Track::default()
    }
}

fn wait_result(loader: &LyricsLoader, current: &Track) -> LyricsResult {
    let deadline = monotonic_seconds() + 2.0;
    while monotonic_seconds() < deadline {
        if let Some(result) = loader.poll(current) {
            return result;
        }
        thread::sleep(Duration::from_millis(2));
    }
    panic!("background result was not delivered");
}

fn wait_flag(flag: &AtomicBool) {
    let deadline = monotonic_seconds() + 2.0;
    while !flag.load(Ordering::Relaxed) && monotonic_seconds() < deadline {
        thread::sleep(Duration::from_millis(2));
    }
    assert!(flag.load(Ordering::Relaxed), "worker did not start");
}

#[test]
fn caches_successful_results_with_lru_eviction() {
    let calls = Arc::new(AtomicUsize::new(0));
    let mut cached = LyricsLoader::with_fetch(2, {
        let calls = Arc::clone(&calls);
        move |current, _| {
            calls.fetch_add(1, Ordering::Relaxed);
            Ok(LyricsResult {
                plain: vec![current.title.clone()],
                ..LyricsResult::default()
            })
        }
    });
    for title in ["First", "Second", "First", "Third", "Second"] {
        let current = track(title, 180.0);
        cached.request(&current);
        assert_eq!(wait_result(&cached, &current).plain[0], title);
    }
    assert_eq!(calls.load(Ordering::Relaxed), 4);

    let other_player = Track {
        title: "SECOND".into(),
        player: "other".into(),
        ..track("Second", 180.0)
    };
    cached.request(&other_player);
    assert!(wait_result(&cached, &other_player).has_lyrics());
    assert_eq!(calls.load(Ordering::Relaxed), 4);
    let extended = track("Second", 240.0);
    cached.request(&extended);
    wait_result(&cached, &extended);
    assert_eq!(calls.load(Ordering::Relaxed), 5);
    cached.close();
    cached.close();
}

#[test]
fn transient_errors_are_delivered_but_not_cached() {
    let attempts = Arc::new(AtomicUsize::new(0));
    let mut loader = LyricsLoader::with_fetch(64, move |_, _| {
        if attempts.fetch_add(1, Ordering::Relaxed) == 0 {
            Err("temporary failure".into())
        } else {
            Ok(LyricsResult {
                synced: vec![TimedLine::new(1.0, "Loaded")],
                ..LyricsResult::default()
            })
        }
    });
    let current = track("Song", 180.0);
    loader.request(&current);
    assert!(
        wait_result(&loader, &current)
            .message
            .contains("temporary failure")
    );
    loader.request(&current);
    assert!(wait_result(&loader, &current).has_lyrics());
    loader.close();
}

#[test]
fn obsolete_work_is_cancelled_and_pending_requests_coalesce() {
    let gate = Arc::new((Mutex::new(false), Condvar::new()));
    let entered = Arc::new(AtomicBool::new(false));
    let first_cancelled = Arc::new(AtomicBool::new(false));
    let calls = Arc::new(AtomicUsize::new(0));
    let mut loader = LyricsLoader::with_fetch(0, {
        let gate = Arc::clone(&gate);
        let entered = Arc::clone(&entered);
        let first_cancelled = Arc::clone(&first_cancelled);
        let calls = Arc::clone(&calls);
        move |song, cancel| {
            calls.fetch_add(1, Ordering::Relaxed);
            if song.title == "First" {
                entered.store(true, Ordering::Relaxed);
                let (lock, condition) = &*gate;
                let released = lock.lock().unwrap();
                let _ = condition
                    .wait_timeout_while(released, Duration::from_secs(2), |released| !*released)
                    .unwrap();
                first_cancelled.store(cancel.load(Ordering::Relaxed), Ordering::Relaxed);
            }
            Ok(LyricsResult {
                plain: vec![song.title.clone()],
                ..LyricsResult::default()
            })
        }
    });
    let first = track("First", 180.0);
    loader.request(&first);
    wait_flag(&entered);
    assert!(loader.poll(&first).is_none());
    loader.request(&track("Skipped", 180.0));
    let latest = track("Latest", 180.0);
    loader.request(&latest);
    {
        let (lock, condition) = &*gate;
        *lock.lock().unwrap() = true;
        condition.notify_one();
    }
    assert_eq!(wait_result(&loader, &latest).plain[0], "Latest");
    assert!(first_cancelled.load(Ordering::Relaxed));
    assert_eq!(calls.load(Ordering::Relaxed), 2);
    assert!(loader.poll(&first).is_none());
    loader.close();
}

#[test]
fn close_cancels_and_reaps_the_worker_promptly() {
    let entered = Arc::new(AtomicBool::new(false));
    let stopped = Arc::new(AtomicBool::new(false));
    let mut loader = LyricsLoader::with_fetch(0, {
        let entered = Arc::clone(&entered);
        let stopped = Arc::clone(&stopped);
        move |_, cancel| {
            entered.store(true, Ordering::Relaxed);
            while !cancel.load(Ordering::Relaxed) {
                thread::sleep(Duration::from_millis(1));
            }
            stopped.store(true, Ordering::Relaxed);
            Ok(LyricsResult::default())
        }
    });
    loader.request(&track("Song", 180.0));
    wait_flag(&entered);
    let start = monotonic_seconds();
    loader.close();
    assert!(stopped.load(Ordering::Relaxed));
    assert!(monotonic_seconds() - start < 0.25);
}
