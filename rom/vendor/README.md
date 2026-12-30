# Vendored: Monocypher 4.0.3

- Source: https://github.com/LoupVaillant/Monocypher/releases/download/4.0.3/monocypher-4.0.3.tar.gz
- Tarball SHA-256: `8cc9bc341a66249016db9bd70e9142d8d0aef9945973744b1ac05dbc55d8ee66`
- Files: `src/monocypher.{c,h}` and `src/optional/monocypher-ed25519.{c,h}` (standard Ed25519 / SHA-512), unmodified.
- Licence: BSD-2-Clause or CC0, at your choice (`LICENCE-monocypher.md`).

Used for Ed25519 signature verification (`crypto_eddsa_check_equation` with an incremental SHA-512) and BLAKE2b for the measurement. Monocypher is **outside the proof scope** (SPEC.md 6.2): it is trusted, not verified here.
