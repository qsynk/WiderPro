# Timelapse recording

Open **File → Timelapse Recording**. Opening the window leaves recording off. Choose a sampling interval of 1–60 seconds and press **Start recording**. Keep the small window open while working. It shows the state, frame count and compressed size.

- The first frame captures the current artwork. After edits, the recorder samples the current frame at the next interval. Several edits within an interval become one sample. Identical consecutive images are skipped. Scrubbing alone does not trigger a sample.
- **Pause** captures a pending edit and stops the timer. Closing the window also pauses. Reopen the window and press **Resume** to continue. **Discard** stops capture and asks before clearing the take.
- **Export animation** pauses recording. Choose **Animated PNG** for lossless colour or **Animated GIF** for a palette-based preview. The filename extension determines the format. Playback runs at 1–50 fps and loops. The export worker checks for cancellation after each frame. Cancelling preserves the take and any existing file.
- Export **before opening another project or quitting**. Frames are temporary. New and Open discard the previous take and turn recording off. Saving the project does not save the take. Recording and discarding do not add undo steps.

## Privacy and limits

The recorder samples the scene renderer, including the output background, camera, effects and any enabled output slate. The slate may contain production or artist details. It does not capture desktop pixels, controls, cursors, keystrokes, audio or other applications. Recording uses memory only, with no network service, telemetry, automatic upload or cache files. Export writes to the path you choose.

Each take stops at 1,800 frames or before the compressed PNG payload would exceed 128 MiB. Earlier frames remain available. The last rendered image, encoder buffers and scene renderer use additional working memory. The longest side is limited to 960 pixels without upscaling. The first frame fixes the output size. Later aspect changes are fitted with black bars.

Capture and PNG compression run on the document thread at sample time. Complex scenes can cause a brief pause. The recorder is for edit progress, not real-time playback or a record of every input event. Export uses the existing APNG and GIF writers with Qt PNG support. FFmpeg and WebP are not required.
