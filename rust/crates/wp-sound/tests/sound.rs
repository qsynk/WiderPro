use wp_sound::*;
fn wave(samples: &[i16], rate: u32, channels: u16) -> Vec<u8> {
    let mut data = b"RIFF".to_vec();
    let size = samples.len() as u32 * 2;
    data.extend((36 + size).to_le_bytes());
    data.extend(b"WAVEfmt \x10\0\0\0\x01\0");
    data.extend(channels.to_le_bytes());
    data.extend(rate.to_le_bytes());
    data.extend((rate * u32::from(channels) * 2).to_le_bytes());
    data.extend((channels * 2).to_le_bytes());
    data.extend(16u16.to_le_bytes());
    data.extend(b"data");
    data.extend(size.to_le_bytes());
    data.extend(samples.iter().flat_map(|s| s.to_le_bytes()));
    data
}
#[test]
fn formats() {
    for ext in ["wav", "flac", "ogg", "mp3", "m4a", "aac"] {
        let data = if ext == "wav" {
            wave(&[1000; 6615], 44100, 1)
        } else {
            std::fs::read(format!("tests/data/tone.{ext}")).unwrap()
        };
        let sound = Sound::decode(data.clone()).unwrap_or_else(|e| panic!("{ext} {e}"));
        assert!((7000..10500).contains(&sound.frames()), "{ext} {}", sound.frames());
        assert!(sound.peak(0, sound.frames()).rms > 300);
        for n in [0, 10, data.len() / 2, data.len() - 3] {
            assert!(Sound::decode(data[..n].to_vec()).is_err(), "{ext} cut to {n}");
        }
    }
}

fn track(sound: &Sound) -> Track<'_> {
    Track {
        gain: 1000,
        mute: false,
        solo: false,
        clips: vec![Clip {
            sound,
            start: 0,
            from: 0,
            to: sound.frames(),
            fade_in: 0,
            fade_out: 0,
            fade_in_offset: 0,
            fade_out_offset: 0,
            gain: 1000,
            keys: &[],
        }],
    }
}
#[test]
fn exact() {
    let s = Sound::decode(wave(&[0, 2000, 4000, 6000], 24000, 1)).unwrap();
    assert_eq!(s.frames(), 8);
    let mut a = track(&s);
    let c = &mut a.clips[0];
    c.start = 1;
    c.from = 1;
    c.to = 7;
    c.fade_in = 2;
    c.fade_out = 2;
    let mut tracks = [a, track(&s)];
    tracks[0].solo = true;
    let mut out = [[99; 2]; 9];
    mix(&tracks, 0, &mut out).unwrap();
    assert_eq!(out, [0, 0, 1000, 3000, 4000, 2500, 0, 0, 0].map(|s| [s; 2]));
    let mut part = [[0; 2]; 4];
    mix(&tracks, 3, &mut part).unwrap();
    assert_eq!(part, out[3..7]);
    tracks[0].mute = true;
    mix(&tracks, 0, &mut out).unwrap();
    assert_eq!(out, [[0; 2]; 9]);
    tracks[0].solo = false;
    tracks[1].gain = 500;
    tracks[1].clips[0].keys = &[Key { at: 0, gain: 0 }, Key { at: 4, gain: 2000 }];
    mix(&tracks, 0, &mut out).unwrap();
    assert_eq!(out[2], [1000; 2]);
    assert_eq!(out[5], [5000; 2]);
}
#[test]
fn stereo_peaks_and_speech() {
    let s = Sound::decode(wave(&[0, -10000, 20000, 15000], 48000, 2)).unwrap();
    let mut out = [[0; 2]; 2];
    mix(&[track(&s)], 0, &mut out).unwrap();
    assert_eq!(out, [[0, -10000], [20000, 15000]]);
    let p = s.peak(0, 2);
    assert_eq!((p.low, p.high), (-10000, 20000));
    assert_eq!(speech(&[[0; 2]; 2000]).shape, 0);
    assert_eq!(speech(&[[4000; 2], [-4000; 2]].repeat(1000)).shape, 5);
}

#[test]
#[ignore = "writes a one-hour temporary audio cache"]
fn hour() {
    use std::time::Instant;
    let bytes = wave(&vec![3000; 8000 * 3600], 8000, 1);
    let now = Instant::now();
    let s = Sound::decode(bytes).unwrap();
    println!("decode and build waveform {:?}", now.elapsed());
    assert_eq!(s.frames(), RATE * 3600);
    let now = Instant::now();
    for _ in 0..100 {
        for i in 0..1920 {
            std::hint::black_box(s.peak(i * 90000, (i + 1) * 90000));
        }
    }
    println!("1920 columns {:?}", now.elapsed() / 100);
    let tracks = [track(&s)];
    let mut data = [[0; 2]; 2048];
    let now = Instant::now();
    for i in 0..1000 {
        mix(&tracks, i * 2048, &mut data).unwrap();
    }
    println!("2048 stereo frames {:?}", now.elapsed() / 1000);
}

#[test]
fn unindexed_mp3() {
    // Skip the ID3 tag and the first frame (the seek table) of our fixture.
    let bytes = include_bytes!("data/tone.mp3");
    let stream = &bytes[20 + 182..];
    assert!(Sound::decode(stream.to_vec()).is_ok());
    assert!(Sound::decode(stream[..stream.len() - 2].to_vec()).is_err());
}

#[test]
fn high_gain_overlap() {
    let s = Sound::decode(wave(&[32767, -32767], 48000, 1)).unwrap();
    let mut tracks = Vec::new();
    for i in 0..2000 {
        let mut t = track(&s);
        t.gain = 8000;
        let c = &mut t.clips[0];
        c.gain = 8000;
        c.keys = &[Key { at: 0, gain: 8000 }];
        c.from = u64::from(i >= 1000);
        tracks.push(t);
    }
    let mut out = [[0; 2]];
    mix(&tracks[..1000], 0, &mut out).unwrap();
    assert_eq!(out, [[32767; 2]]);
    mix(&tracks, 0, &mut out).unwrap();
    assert_eq!(out, [[0; 2]]);
}
