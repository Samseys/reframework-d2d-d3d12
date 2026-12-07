# windows_tables

Regenerates `src/text/WindowsTables.hpp`, the font fallback and attaching characters measured on Windows that the
plugin uses under Wine. Run it after a Windows update that changes fonts or Unicode:

```
cmake --build build --target windows_tables
windows_tables.exe <repository>\src\text\WindowsTables.hpp
```
