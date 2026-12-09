# numkit/io

[![License: 0BSD](https://img.shields.io/badge/License-0BSD-blue.svg)](LICENSE)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](https://en.wikipedia.org/wiki/C%2B%2B20)

File I/O, delimited text, filesystem commands, JSON, HTTP client, ZIP/GZIP archives, `.mat` persistence, and spreadsheet/table I/O module for **[NumKit](https://github.com/numkit/numkit)**, backed by `keel::csv`, `keel::xls`, `keel::matfile`, `keel::compress`, `keel::http`, and `keel::json`.

---

## SAST Tools

[![PVS-Studio](https://img.shields.io/badge/PVS--Studio-SAST%20Verified-01a8e5?style=for-the-badge)](https://pvs-studio.com/pvs-studio/?utm_source=website&utm_medium=github&utm_campaign=open_source)

[PVS-Studio](https://pvs-studio.com/pvs-studio/?utm_source=website&utm_medium=github&utm_campaign=open_source) - static code analyzer for Enterprise (C, C++, C#, Go, and Java) and Web (JS and TS) development.

---

## Features

- **Stream & Console I/O (`include/numkit/io.hpp`)**: `fopen`, `fclose`, `fgetl`, `fgets`, `feof`, `ferror`, `ftell`, `fseek`, `frewind`, `fread`, `fwrite`, `disp`, `display`, `fprintf`, `fscanf`, `textscan`, `textread`.
- **CSV, Delimited Text & File Helpers**: `csvread`, `csvwrite`, `dlmread`, `dlmwrite`, `readmatrix`, `writematrix`, `fileread`, `readlines`, `writelines`, `type`, plus VFS-free string helpers (`csvreadFromString`, `csvwriteToString`, `readmatrixFromString`, `writematrixToString`).
- **Paths & Filesystem Operations**: `filesep`, `fullfile`, `fileparts`, `tempdir`, `tempname`, `genpath`, `pathsep`, `pwd`, `cd`, `mkdir`, `rmdir`, `dir`, `isfile`, `isfolder` routed through `numkit::FsContext`.
- **JSON, Web, Archives & Persistence**: `jsonencode`, `jsondecode`, `weboptions`, `urlread`, `webread`, `websave`, ZIP/GZIP/TAR archive operations, `.mat` `save`/`load` persistence, and tabular/spreadsheet I/O.

---

## Building & Testing

CMake target: `numkit_io` (alias `numkit::io`), test binary: `numkit_io_test` (`tests/cpp_api_test.cpp`).

```bash
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

---

## License

This software is released under the **[BSD Zero Clause License (0BSD)](LICENSE)**.
