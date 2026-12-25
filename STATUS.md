# Status

All eight stages are implemented. Live server tests have passed from the command line and the editor.

## Commands run

```bash
cmake --preset release -DHELIX_WERROR=ON && cmake --build --preset release && ctest --preset release
```
```bash
cmake --preset sanitised -DHELIX_WERROR=ON && cmake --build --preset sanitised && ctest --preset sanitised
```
```bash
cmake --preset editor -DCMAKE_PREFIX_PATH="$HOME/Qt/6.8.3" && cmake --build --preset editor && ctest --preset editor
```

## Known failures

None.

## Next unfinished test

The editor on Windows, and live sound on Windows and Linux. Live results are in [docs/test-report.md](docs/test-report.md#live-scsynth).

Details: [docs/test-report.md](docs/test-report.md).
