# The Rust part of WiderPro

WiderPro is moving from C++ to Rust piece by piece. The application keeps
working all the time: a part is written in Rust, linked into the Qt application
through a small C interface, and takes over once it is as good or better.

| Crate | What it does |
| --- | --- |
| `wp-fx` | Layer effects: the list of all effects with their settings, and the pixels of those written in Rust |
| `wp-project` | The project file: compressed, checked chunks, written safely |
| `wp-ffi` | The C interface (`include/widerpro_rs.h`) and the static library the application links |

The normal CMake build runs Cargo by itself. To work on the crates alone:

```bash
cd rust
cargo test
cargo clippy --all-targets -- -D warnings
cargo run --release --example show -- out.png lensBlur radius=20   # look at an effect
cargo run --release --example show -- time                         # measure all of them
```

## Moved so far

| Part | State |
| --- | --- |
| Project file container | Rust (`wp-project`); the project itself is still put together by `src/io` |
| Effects 27 to 73 (47 effects) | Rust |
| Effects 0 to 26 | listed in Rust, drawn by `src/render/Effects.cpp` |
| Everything else | C++ |

## Adding an effect

One entry in the table of its file in `crates/wp-fx/src` (a new number, never
one that was used before: project files store it) and one function. Panels,
menus, search, shortcuts, MCP and files know it from the table.
