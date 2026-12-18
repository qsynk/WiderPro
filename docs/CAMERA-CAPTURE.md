# Camera line tests (G145)

Select an empty cell on a visible, unlocked drawing layer with bitmap Colour art.
Choose **Timeline → Camera Line Test**. Opening the dialog stops playback and
checks camera permission. Pick a camera from the list. If a device is missing,
connect it and click **Refresh**. After an access denial, check system privacy
settings and reopen the dialog.

**Capture & Advance** saves a frame from the preview stream in the indicated
cell. Each shot becomes a separate drawing and a single undo step. The image
is centered in layer space and scaled to fit the scene camera without cropping.
Layer transforms still apply. For a single-layer selection the first selected
frame is used, otherwise the target is the current layer and frame.

Wait for a new preview frame before taking the next shot. Capture stops at an
occupied cell (including holds) or the scene end. Close the dialog and select
a new empty cell or extend the scene to continue. Mask, sub-layer, alpha-locked,
selection, linked and retimed layers are excluded. **Close** and **Escape**
release the device and discard the pending preview. Completed shots remain
in the document and can be undone individually.

The command uses Qt Multimedia video input. It takes the current video frame
at the device's negotiated resolution. There is no still-photo mode, tethered
DSLR control, RAW capture, scanner integration or audio recording. A DSLR in
webcam mode or a capture card may work if exposed as a Qt video input. This
has not been verified. Tests use a simulated camera. No physical camera or
platform permission prompt was tested.

## Build and release checks

Qt 6.8+ with the matching Qt Multimedia module enables the command by default.
Without it the application builds with the command omitted. To disable the
backend explicitly use `-DWIDERPRO_CAMERA=OFF`.

Agent 1 should include the matching Qt Multimedia package on camera-enabled
builders and check the deployed multimedia backend, its runtime libraries
and camera permission plugins. On macOS verify the generated bundle's
`NSCameraUsageDescription`, signing and camera entitlement where required.
Check device access in a clean installation on each target platform.

For hardware validation use two cameras and a sheet marked on one corner.
Check that launch leaves both cameras idle, the selected camera alone previews,
switching releases the first device and the saved image matches the preview.
Test denial, hot unplug, reconnect with Refresh, undo/redo, and whether another
application can use the camera immediately after closing the dialog.
