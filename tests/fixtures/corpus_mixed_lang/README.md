# Mixed-Language Test Corpus

This directory contains synthetic source files used for Phase 0
integration tests of the LOC indexer and query engine.

## Languages

- C++ (src/)
- Python (app/)
- JavaScript (app/)
- Go (lib/)

## Symbols

The files include free functions, classes, methods, and structs
to validate symbol extraction and cross-language posting behavior.

## Usage

Run LOC indexer against this directory and verify that symbols
are extracted with correct positions and occurrence counts.
