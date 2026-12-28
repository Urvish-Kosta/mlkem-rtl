# Changelog

## 1.0.0 - 2026-12-28

- Accelerator core for ML-KEM decryption with first-order masking: NTT, inverse NTT,
  multiply-accumulate and masked message decoding.
- Unprotected configuration for comparison.
- Trivium mask generator and memory-mapped bus wrapper.
- Integration with riscv-rv32im-core, driver, and decryption program for ML-KEM-512,
  768 and 1024.
- Gate-level leakage tests: share separation, probing and fixed-versus-random t-test.
- Reference model, mutation tests, area and latency reports.

### Fixed during development

- The masked decoder leaked through registers that held their value. See
  docs/side-channel.md.
