# Embedding Example 07 - interactive calculator (C++ API)

Runs the line-based calculator guest program through the embedding API and
forwards host console input to VM stdin using `set_stdin_hook`.

The guest accepts one expression per line:

- `12 + 34`
- `10*5`
- `-7 / 2`

Type `q` and press Enter to exit.

**Note on output:** this guest prints through the console device
(`OUTSTR` to port 1). The embedded engine registers no devices by default, so
those writes are dropped — run with `--debug` to see the hook-level I/O, or
register a console device via the engine if you need the prompt/result
visible. For guests that print through `sys_write` (INT 0x80), the
`set_stdout_hook` captures output directly (see example 05).

## Run

From WSL:

```bash
make run
```

For verbose hook/debug output:

```bash
./embedding_07_calculator_stdin_cpp line_calculator.hex --debug
```
