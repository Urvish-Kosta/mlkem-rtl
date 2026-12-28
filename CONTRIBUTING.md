# Contributing

Issues, questions and patches are welcome. The most useful contributions are an input
that gives a wrong result, or a leak the tests miss.

## Rules

- Every stated result must come from a committed script. Run `make report` to refresh
  the tables; do not edit them by hand.
- A change to `rtl/` must pass `make test leakage mutants`.
- A new protection needs a variant without it that the leakage tests catch.

## Style

- SystemVerilog: `always_ff` and `always_comb`, explicit types, one module per file.
- Commit messages follow Conventional Commits (`feat:`, `fix:`, `docs:`, `test:`), one
  logical change each.
