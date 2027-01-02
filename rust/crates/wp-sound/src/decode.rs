use super::*;
use std::io::{BufWriter, Cursor, ErrorKind, Write};
use symphonia::core::{
    audio::SampleBuffer, codecs::CODEC_TYPE_FLAC, errors::Error, formats::FormatOptions,
    io::MediaSourceStream, probe::Hint,
};
use symphonia::default::{get_codecs, get_probe};

const CUT: &str = "Incomplete sound file";

// Layer III streams from recorders often have no Xing frame count. Check
// each declared frame boundary, allowing metadata at either end.
fn check_mp3(mut data: &[u8]) -> Result<(), &'static str> {
    while !data.is_empty() {
        if data.starts_with(b"TAG")
            || data.starts_with(b"APETAGEX")
            || data.starts_with(b"ID3")
            || data[0] == 0
        {
            break;
        }
        if data.len() < 4 || data[0] != 0xff || data[1] & 0xe6 != 0xe2 {
            return Err(CUT);
        }
        let version = (data[1] >> 3) & 3;
        let rate_index = usize::from((data[2] >> 2) & 3);
        let rate = [44100, 48000, 32000].get(rate_index).ok_or(CUT)?
            / match version {
                3 => 1,
                2 => 2,
                0 => 4,
                _ => return Err(CUT),
            };
        let rates = if version == 3 {
            [0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320]
        } else {
            [0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160]
        };
        let kbps = *rates.get(usize::from(data[2] >> 4)).ok_or(CUT)?;
        if kbps == 0 {
            break;
        } // Free-format streams have no declared bitrate.
        let scale = if version == 3 { 144000 } else { 72000 };
        let size = kbps * scale / rate + usize::from((data[2] >> 1) & 1);
        data = data.get(size..).ok_or(CUT)?;
    }
    Ok(())
}

// Several demuxers report both a clean end and a short read as UnexpectedEof.
fn check_length(bytes: &[u8]) -> Result<(), &'static str> {
    let mut bytes = bytes;
    while bytes.starts_with(b"ID3") {
        let header = bytes.get(..10).ok_or(CUT)?;
        let size = header[6..10].iter().fold(0usize, |n, b| n * 128 + usize::from(*b & 127));
        bytes = bytes.get(10 + size..).ok_or(CUT)?;
    }
    if bytes.len() < 12 {
        return Err(CUT);
    }
    if bytes[0] == 0xff && bytes[1] & 0xe6 == 0xe2 {
        check_mp3(bytes)?;
    }
    if bytes.starts_with(b"RIFF")
        && u32::from_le_bytes(bytes[4..8].try_into().unwrap()) as usize + 8 > bytes.len()
    {
        return Err(CUT);
    }
    if bytes[0] == 0xff && bytes[1] & 0xf6 == 0xf0 {
        let mut frames = bytes;
        while !frames.is_empty() {
            if frames.len() < 7 || frames[0] != 0xff || frames[1] & 0xf6 != 0xf0 {
                return Err(CUT);
            }
            let len = (usize::from(frames[3] & 3) << 11)
                | (usize::from(frames[4]) << 3)
                | usize::from(frames[5] >> 5);
            if len < 7 {
                return Err(CUT);
            }
            frames = frames.get(len..).ok_or(CUT)?;
        }
    }
    if bytes.starts_with(b"OggS") {
        let mut pages = bytes;
        loop {
            if pages.len() < 27 || !pages.starts_with(b"OggS") {
                return Err(CUT);
            }
            let header = 27 + usize::from(pages[26]);
            let body: usize =
                pages.get(27..header).ok_or(CUT)?.iter().map(|&b| usize::from(b)).sum();
            let last = pages[5] & 4 != 0;
            pages = pages.get(header + body..).ok_or(CUT)?;
            if pages.is_empty() {
                if !last {
                    return Err(CUT);
                }
                break;
            }
        }
    }
    if &bytes[4..8] == b"ftyp" {
        let mut atoms = bytes;
        while !atoms.is_empty() {
            let size = u32::from_be_bytes(atoms.get(..4).ok_or(CUT)?.try_into().unwrap()) as usize;
            let size = match size {
                0 => break,
                1 => u64::from_be_bytes(atoms.get(8..16).ok_or(CUT)?.try_into().unwrap()) as usize,
                n => n,
            };
            if size < 8 {
                return Err(CUT);
            }
            atoms = atoms.get(size..).ok_or(CUT)?;
        }
    }
    Ok(())
}

struct Cache {
    writer: BufWriter<File>,
    bins: Vec<Peak>,
    frames: u64,
    peak: Peak,
    energy: u64,
}

impl Cache {
    fn write(&mut self, s: Stereo) -> io::Result<()> {
        self.writer.write_all(bytemuck::bytes_of(&s))?;
        if self.frames % BIN == 0 {
            self.peak.low = s[0];
            self.peak.high = s[0];
        }
        for value in s {
            self.peak.low = self.peak.low.min(value);
            self.peak.high = self.peak.high.max(value);
            self.energy += i64::from(value).unsigned_abs().pow(2);
        }
        self.frames += 1;
        if self.frames % BIN == 0 {
            self.flush_bin(BIN)
        }
        if self.frames > RATE * 60 * 60 * 12 {
            return Err(io::Error::other("Sound exceeds twelve hours"));
        }
        Ok(())
    }
    fn flush_bin(&mut self, n: u64) {
        self.peak.rms = (self.energy / (2 * n)).isqrt() as u16;
        self.bins.push(std::mem::take(&mut self.peak));
        self.energy = 0;
    }
    fn finish(mut self) -> io::Result<Sound> {
        self.writer.flush()?;
        if self.frames % BIN != 0 {
            self.flush_bin(self.frames % BIN)
        }
        let mut levels = vec![self.bins];
        while levels.last().unwrap().len() > 1 {
            levels.push(levels.last().unwrap().chunks(4).map(combine).collect());
        }
        Ok(Sound {
            file: Mutex::new(self.writer.into_inner().map_err(|e| e.into_error())?),
            frames: self.frames,
            levels,
        })
    }
}

impl Sound {
    pub fn decode(bytes: Vec<u8>) -> Result<Self, String> {
        std::panic::catch_unwind(|| decode(bytes))
            .unwrap_or_else(|_| Err("Damaged sound file".into()))
    }
}

fn decode(bytes: Vec<u8>) -> Result<Sound, String> {
    check_length(&bytes)?;
    let xing = bytes.windows(4).take(4096).any(|w| w == b"Xing" || w == b"Info");
    let wav = bytes.starts_with(b"RIFF");
    let stream = MediaSourceStream::new(Box::new(Cursor::new(bytes)), Default::default());
    let opts = FormatOptions { enable_gapless: true, ..Default::default() };
    let msg = |e: Error| e.to_string();
    let mut format =
        get_probe().format(&Hint::new(), stream, &opts, &Default::default()).map_err(msg)?.format;
    let track = format.default_track().ok_or("No sound track")?;
    let id = track.id;
    let expected = track.codec_params.n_frames;
    let exact = wav
        || (xing && track.codec_params.codec == symphonia::core::codecs::CODEC_TYPE_MP3)
        || track.codec_params.codec == CODEC_TYPE_FLAC;
    let params = &track.codec_params;
    if params.channels.is_some_and(|c| !(1..=2).contains(&c.count()))
        || params.sample_rate.is_some_and(|rate| !(4000..=384000).contains(&rate))
        || params.max_frames_per_packet.is_some_and(|n| n > 1_048_576)
    {
        return Err("Unsupported audio format or packet size".into());
    }
    let mut decoder = get_codecs().make(&track.codec_params, &Default::default()).map_err(msg)?;
    let disk = |e: io::Error| e.to_string();
    let mut cache = Cache {
        writer: BufWriter::new(tempfile::tempfile().map_err(disk)?),
        bins: vec![],
        frames: 0,
        peak: Peak::default(),
        energy: 0,
    };
    let mut rate = 0;
    let mut count = 0;
    let mut prev = [0i16; 2];
    loop {
        let packet = match format.next_packet() {
            Ok(p) => p,
            Err(Error::IoError(e)) if e.kind() == ErrorKind::UnexpectedEof => break,
            Err(e) => return Err(msg(e)),
        };
        if packet.track_id() != id {
            continue;
        }
        let buf = decoder.decode(&packet).map_err(msg)?;
        let spec = *buf.spec();
        let channels = spec.channels.count();
        if !(1..=2).contains(&channels)
            || !(4000..=384000).contains(&spec.rate)
            || (rate != 0 && rate != u64::from(spec.rate))
        {
            return Err("Expected mono or stereo at a constant sample rate".into());
        }
        rate = u64::from(spec.rate);
        let mut pcm = SampleBuffer::<i16>::new(buf.frames() as u64, spec);
        pcm.copy_interleaved_ref(buf);
        for s in pcm.samples().chunks_exact(channels) {
            let next = [s[0], s[channels - 1]];
            // Absolute rational positions keep fractional phases across packets.
            while cache.frames * rate <= count * RATE {
                let back = (count * RATE - cache.frames * rate) as i64;
                let sample = std::array::from_fn(|i| {
                    let b = i64::from(next[i]);
                    (b + (i64::from(prev[i]) - b) * back / RATE as i64) as i16
                });
                cache.write(sample).map_err(disk)?;
            }
            prev = next;
            count += 1;
        }
    }
    if count == 0 || (exact && expected.is_some_and(|n| count < n)) {
        return Err(CUT.into());
    }
    while cache.frames * rate < count * RATE {
        cache.write(prev).map_err(disk)?
    }
    cache.finish().map_err(disk)
}
