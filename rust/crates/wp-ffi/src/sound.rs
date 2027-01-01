//! Borrowed arrays are only used for the duration of the call.
use crate::project::{WpError, guard};
use std::{io, ptr, slice};
use wp_sound::{Clip, Key, Peak, Sound, Speech, Stereo, Track};

#[repr(C)]
pub struct WpSoundClip {
    source: *const Sound,
    start: u64,
    from: u64,
    to: u64,
    fade_in: u64,
    fade_out: u64,
    fade_in_offset: u64,
    fade_out_offset: u64,
    keys: *const Key,
    key_count: i32,
    gain: u32,
}
#[repr(C)]
pub struct WpSoundTrack {
    clips: *const WpSoundClip,
    count: i32,
    gain: u32,
    mute: i32,
    solo: i32,
}

fn invalid() -> io::Error {
    io::Error::other("Invalid sound buffer")
}

unsafe fn array<'a, T>(p: *const T, n: i32) -> io::Result<&'a [T]> {
    if n == 0 {
        return Ok(&[]);
    }
    if p.is_null() || n < 0 {
        return Err(invalid());
    }
    // SAFETY: the caller supplies n initialised elements.
    Ok(unsafe { slice::from_raw_parts(p, n as usize) })
}

/// # Safety
/// The input spans length bytes and error is writable or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_sound_decode(
    bytes: *const u8,
    length: i64,
    error: *mut WpError,
) -> *mut Sound {
    guard(error, ptr::null_mut(), || {
        if bytes.is_null() || length <= 0 || length > i64::from(u32::MAX) {
            return Err(invalid());
        }
        let data = unsafe { slice::from_raw_parts(bytes, length as usize) }.to_vec();
        let sound = Sound::decode(data).map_err(io::Error::other)?;
        Ok(Box::into_raw(Box::new(sound)))
    })
}

/// # Safety
/// An unused handle returned by decode, once only, or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_sound_free(source: *mut Sound) {
    guard(ptr::null_mut(), (), || {
        if !source.is_null() {
            drop(unsafe { Box::from_raw(source) })
        }
        Ok(())
    })
}

/// # Safety
/// A live handle or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_sound_frames(source: *const Sound) -> u64 {
    guard(ptr::null_mut(), 0, || Ok(unsafe { source.as_ref() }.ok_or_else(invalid)?.frames()))
}

/// # Safety
/// A live handle or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_sound_peak(source: *const Sound, from: u64, to: u64) -> Peak {
    guard(ptr::null_mut(), Peak::default(), || {
        Ok(unsafe { source.as_ref() }.ok_or_else(invalid)?.peak(from, to))
    })
}

/// # Safety
/// Arrays match their counts. All source handles are live and stereo points
/// to frames writable pairs, separate from the inputs.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_sound_mix(
    tracks: *const WpSoundTrack,
    count: i32,
    first: u64,
    stereo: *mut Stereo,
    frames: i32,
) -> i32 {
    guard(ptr::null_mut(), 0, || {
        if stereo.is_null() || frames <= 0 {
            return Err(invalid());
        }
        let mut input = Vec::new();
        for t in unsafe { array(tracks, count)? } {
            let mut clips = Vec::new();
            for c in unsafe { array(t.clips, t.count)? } {
                clips.push(Clip {
                    sound: unsafe { c.source.as_ref() }.ok_or_else(invalid)?,
                    start: c.start,
                    from: c.from,
                    to: c.to,
                    fade_in: c.fade_in,
                    fade_out: c.fade_out,
                    fade_in_offset: c.fade_in_offset,
                    fade_out_offset: c.fade_out_offset,
                    gain: c.gain,
                    keys: unsafe { array(c.keys, c.key_count)? },
                });
            }
            input.push(Track { clips, gain: t.gain, mute: t.mute != 0, solo: t.solo != 0 });
        }
        wp_sound::mix(&input, first, unsafe {
            slice::from_raw_parts_mut(stereo, frames as usize)
        })?;
        Ok(1)
    })
}

/// # Safety
/// stereo points to frames readable pairs.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_sound_speech(stereo: *const Stereo, frames: i32) -> Speech {
    guard(ptr::null_mut(), Speech::default(), || {
        Ok(wp_sound::speech(unsafe { array(stereo, frames)? }))
    })
}

#[test]
fn bad_input() {
    let mut error = WpError { code: 0, text: [0; 200] };
    unsafe {
        assert!(wp_sound_decode(b"bad".as_ptr(), 3, &mut error).is_null());
        assert_ne!(error.text[0], 0);
        assert_eq!(wp_sound_mix(ptr::null(), 1, 0, ptr::null_mut(), 1), 0);
        wp_sound_free(ptr::null_mut());
    }
}
