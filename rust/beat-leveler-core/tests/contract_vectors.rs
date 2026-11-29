//! The onset contract vectors (contract/onset-vectors) reproduced by the Rust
//! core alone: the generator of the README written again in Rust, the default
//! detector, and the expected events and flux from the CSV files. The C++ test
//! `tests/test_contract_vectors.cpp` checks the same files.

use std::collections::BTreeMap;
use std::fs;
use std::path::PathBuf;

use beat_event::OnsetEvent;
use beat_leveler_core::{DetectionSource, DetectorConfig, StreamingDetector, zeroed_in};

struct Hit {
    seconds: f64,
    level: f64,
    noise: bool,
    tone_hz: f64,
    decay_seconds: f64,
    click: f64,
}

struct Scenario {
    name: String,
    rate: f64,
    seconds: f64,
    seed: u32,
    hits: Vec<Hit>,
}

fn directory() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../contract/onset-vectors")
}

fn rows(file: &str) -> Vec<Vec<String>> {
    let text = fs::read_to_string(directory().join(file)).unwrap_or_default();
    text.lines()
        .skip(1)
        .filter(|line| !line.is_empty())
        .map(|line| line.split(',').map(str::to_owned).collect())
        .collect()
}

fn number<T: std::str::FromStr + Default>(field: &str) -> T {
    field.parse().unwrap_or_default()
}

fn scenarios() -> Vec<Scenario> {
    let mut result: Vec<Scenario> = Vec::new();
    for row in rows("scenarios.csv") {
        assert_eq!(row.len(), 10, "scenarios.csv row {row:?}");
        if result.last().is_none_or(|last| last.name != row[0]) {
            result.push(Scenario {
                name: row[0].clone(),
                rate: number(&row[1]),
                seconds: number(&row[2]),
                seed: number(&row[3]),
                hits: Vec::new(),
            });
        }
        if let Some(scenario) = result.last_mut() {
            scenario.hits.push(Hit {
                seconds: number(&row[4]),
                level: number(&row[5]),
                noise: row[6] == "noise",
                tone_hz: number(&row[7]),
                decay_seconds: number(&row[8]),
                click: number(&row[9]),
            });
        }
    }
    result
}

/// The generator of contract/onset-vectors/README.md, step by step.
fn render(scenario: &Scenario) -> Vec<f32> {
    let pi = std::f64::consts::PI;
    let length = (scenario.seconds * scenario.rate).round() as usize;
    let mut signal = vec![0.0f32; length];
    let mut state = scenario.seed;
    let mut noise = || {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        (state >> 8) as f32 * (1.0 / 8_388_608.0) - 1.0
    };
    for hit in &scenario.hits {
        let start = (hit.seconds * scenario.rate).round() as usize;
        let end = length.min(start + (1.5 * scenario.rate).round() as usize);
        for (index, sample) in signal.iter_mut().enumerate().take(end).skip(start) {
            let time = (index - start) as f64 / scenario.rate;
            let random = f64::from(noise());
            let value = if hit.noise {
                (0.7 * random + 0.3 * (2.0 * pi * 200.0 * time).sin())
                    * (-time / hit.decay_seconds).exp()
            } else {
                (2.0 * pi * hit.tone_hz * time).sin() * (-time / hit.decay_seconds).exp()
                    + hit.click * random * (-time / 0.003).exp()
            };
            *sample += (hit.level * value) as f32;
        }
    }
    signal
}

#[test]
fn the_rust_detector_reproduces_the_contract_vectors() {
    let all = scenarios();
    assert!(
        all.len() >= 6,
        "contract/onset-vectors/scenarios.csv not found or short"
    );
    let mut expected_events: BTreeMap<String, Vec<Vec<String>>> = BTreeMap::new();
    let mut expected_flux: BTreeMap<String, Vec<Vec<String>>> = BTreeMap::new();
    for row in rows("events.csv") {
        expected_events.entry(row[0].clone()).or_default().push(row);
    }
    for row in rows("flux.csv") {
        expected_flux.entry(row[0].clone()).or_default().push(row);
    }

    let mut slot = Box::<StreamingDetector>::new_uninit();
    zeroed_in(&mut slot).initialize();
    // SAFETY: `zeroed_in` and `initialize` filled every byte of the slot.
    let mut detector = unsafe { slot.assume_init() };

    for scenario in &all {
        let config = DetectorConfig {
            sample_rate: scenario.rate,
            ..DetectorConfig::default()
        };
        assert_eq!(detector.prepare(&config), Ok(()));
        let signal = render(scenario);
        let mut events = [OnsetEvent::default(); 8];
        let mut found = Vec::new();
        let mut flux = Vec::new();
        let mut offset = 0;
        // The first window as one block, then one hop at a time.
        while offset < signal.len() {
            let wanted = if offset == 0 {
                detector.window_samples()
            } else {
                detector.hop_samples()
            };
            let count = wanted.min(signal.len() - offset);
            let written = detector.process(
                &[&signal[offset..offset + count]],
                &mut events,
                DetectionSource::Stereo,
            );
            found.extend_from_slice(&events[..written]);
            offset += count;
            if count == wanted {
                flux.push((offset as i64, detector.last_flux()));
            }
        }

        let name = &scenario.name;
        let events = expected_events
            .get(name)
            .map(Vec::as_slice)
            .unwrap_or_default();
        assert_eq!(found.len(), events.len(), "{name}: event count");
        for (event, row) in found.iter().zip(events) {
            assert_eq!(event.id, number::<u64>(&row[1]), "{name}: id");
            assert_eq!(
                event.onset_sample,
                number::<i64>(&row[2]),
                "{name}: onset of event {}",
                event.id
            );
            assert_eq!(
                event.decision_ready_sample,
                number::<i64>(&row[3]),
                "{name}: ready of event {}",
                event.id
            );
            let confidence: f32 = number(&row[4]);
            assert!(
                (event.confidence - confidence).abs() <= 1.0e-5,
                "{name}: confidence of event {}",
                event.id
            );
        }
        let rows = expected_flux
            .get(name)
            .map(Vec::as_slice)
            .unwrap_or_default();
        assert_eq!(flux.len(), rows.len(), "{name}: frame count");
        let differing = flux
            .iter()
            .zip(rows)
            .filter(|((end, value), row)| {
                let expected: f32 = number(&row[2]);
                *end != number::<i64>(&row[1])
                    || (value - expected).abs() > 1.0e-5 * expected.max(1.0)
            })
            .count();
        assert_eq!(differing, 0, "{name}: frames with a different flux");
    }
}
