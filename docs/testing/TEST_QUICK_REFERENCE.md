# DemiEngine Test Commands - Quick Reference

## Quick Commands

| Command                          | Tests Run                           | Use Case                     |
| -------------------------------- | ----------------------------------- | ---------------------------- |
| `make test`                      | Unit tests                          | Pre-commit / CI              |
| `./bin/demi-engine-debug -ut`    | Built-in unit tests                 | Fast dev feedback            |
| `./bin/demi-engine-debug -at`    | All in-assembly tests               | VM/opcode + integration flow |

## Full Commands

### Unit Tests

```bash
./bin/demi-engine-debug -t
./bin/demi-engine-debug -ut
make test
```

### In-Assembly Tests Only

```bash
./bin/demi-engine-debug -at

# Quiet mode (results-focused)
./bin/demi-engine-debug -atq
```

### Filter Test Output

`--test-filter` affects *output*, not which tests are executed.

```bash
./bin/demi-engine-debug -ut --test-filter fails
./bin/demi-engine-debug -ut --test-filter success   # alias: pass

./bin/demi-engine-debug -at --test-filter fails
./bin/demi-engine-debug -at --test-filter success   # alias: pass
```

## Current Test Counts

Run the runners for live counts; the suite grows over time:

```bash
./bin/demi-engine-debug -t     # unit tests
./bin/demi-engine-debug -at    # assembly tests
```
