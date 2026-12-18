# Exposure sheet CSV

Choose **Timeline → Export Timesheet as CSV** to save the entire cut. The exporter takes a snapshot of the current sheet, including unsaved edits. Cancelling before the final commit preserves an existing destination. No codec or extra package is needed.

Each record represents one scene frame in order, starting at 1. The FPS column uses a decimal point. Speaker and dialogue repeat across the inclusive range of the active dialogue entry. The last two columns contain per-frame camera instructions and memos.

Between them, each drawing layer has a numbered group of five columns. The number distinguishes duplicate names. The layer order and correction-layer policy follow the PDF sheet. Hidden drawing layers remain on the sheet. Saved selection masks are omitted.

| Field | Value |
| --- | --- |
| Cel | Drawing name on every exposed frame, including holds. Empty for a blank frame. |
| State | `start` for the first exposure of a run, `hold` for a consecutive repeat and `blank` for an empty cell. |
| Mark | K for key, B for breakdown, I for in-between or empty. |
| Retake | Retake round, or empty when unmarked. |
| Note | Cell note for that frame. |

This is the editable exposure grid. Playback remapping, chart graphics, camera transforms and composited visibility are outside the CSV.

## Importing the file

Use UTF-8 with a comma delimiter and double quotes. Records end with CRLF. Every field is quoted, embedded quotes double, and embedded line breaks stay inside the field. Import drawing names and free text as **text** in a spreadsheet to preserve leading zeros and prevent formula evaluation. CSV quoting alone does not override spreadsheet type inference. The exporter preserves the original strings.
