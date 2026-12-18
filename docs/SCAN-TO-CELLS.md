# Scan into timesheet cells (G140)

On Windows, install a TWAIN Data Source Manager (`TWAINDSM.dll` in the system directory) and a scanner source matching the application's architecture. For a 64-bit build, both must be 64-bit. WiderPro loads the manager only when scanning. The command is hidden on Linux and macOS.

## Scan a batch

1. Choose an editable drawing layer with bitmap Line art. Leave mask and sub-layer editing. Unlock the layer, its parents and alpha. Choose the first empty cell.
2. Open **Timeline → Scan into Cells…**. Select the scanner. **First frame** defaults to the start of a single-layer selection on the active layer or the current frame. Adjust it and set **Frames per page** (1–100).
3. For multiple sheets, enable **Use document feeder** and set **Maximum pages** (1–100). The whole requested range must already exist and be empty, including holds. For example, three pages on twos starting at frame 5 need frames 5 through 10 free.
4. Click **Scan…**. Check the count and use **Page** to inspect each scan. A clean early end lets you review the pages received. If only two sheets arrived in the example, they would occupy frames 5–6 and 7–8. Frames 9–10 would stay empty.
5. Drag a crop box or enter X, Y, width and height in source pixels, measured from the top left starting at zero. The same rectangle must fit every page. **Reset to full pages** keeps each original extent, including mixed sizes.
6. White pages are drawings by default. **Skip white crops** drops pages with every red, green and blue value at least 250 inside the crop. Kept pages close up without gaps. Check faint pencil lines before using this option.
7. Click **Insert into cells**. Each kept page becomes a new centered, opaque bitmap drawing. Camera fit changes its scale proportionally in layer coordinates. Disable fit to keep native pixel scale. Existing layer transforms still apply. Undo or redo the entire insertion in one step.

Pages stay in memory until insertion. Cancel at progress or review to discard them. Cancellation waits for any blocking driver call to return and cannot reverse physical paper movement. A jam, invalid page, failed transfer or changed target leaves the document untouched. Reload the batch before retrying. If every page was skipped, nothing is inserted.

## Driver and resource limits

- The adapter requests native, non-interactive TWAIN transfer with driver defaults for resolution and colour. It requires a unique manufacturer, family and product name match when reopening the selected source. WIA, legacy `twain_32.dll`, vendor settings dialogs and memory/file transfers are unsupported.
- The feeder must accept enablement. Automatic feeding and the transfer count depend on the driver. WiderPro stops at its own page limit. The initial ready event has a two-minute timeout. This cannot interrupt a stalled driver call.
- Supported uncompressed Windows DIBs have 40, 108 or 124 byte headers, 1/4/8-bit indexed or 24/32-bit BGR pixels. Alpha, DPI and colour profiles are ignored. No deskew or paper removal is applied.
- Each side is limited to 16,384 pixels and the batch to 64 million pixels **before** cropping or skipping white pages. Reduce the number of sheets or the scanner's default resolution for larger scans.

## Windows hardware verification still needed

- Check missing DSM, no devices, two installed sources, unplug/reconnect and device reselection. Confirm the selected device scans again after cancellation.
- Scan real monochrome, grayscale and colour targets. Verify orientation, page order, crop alignment, scale and legibility after save and reopen.
- Try a flatbed, a full feeder, fewer sheets than requested, an empty feeder and more sheets than requested. Confirm physical feeding stops as expected and check the driver's end-of-paper reporting.
- Exercise driver cancellation during warm-up and transfer, jam recovery and repeated scans. Check that the source closes, the UI recovers and failed batches add no undo entry.

The portable `tst_scan_cells` suite uses a simulated scanner. It exercises review, insertion and failure handling without requiring drivers.
