# AGENTS.md

This project is a WIP implementation of the CoAP protocol in modern C++ (C++17). It especially targets small embedded systems (for example STM32 Cortex-M MCU series) in a functional safety context.

## Code style

- Google C++ Style Guide
- Do not use the heap, but rely on memory pools if dynamic allocation is required
- Do not use platform-dependant (e.g. WinAPI or POSIX) code in core components (only in interface implementations)
- Use the convention `<name>IF` for interfaces

## Comments

- Doc comments on types, functions and aliases describe WHAT they do and their contract: behaviour, parameters, return value, preconditions, lifetime requirements and observable side effects.
- Leave out implementation details and rationale (how it works internally, which components call it, why it was designed that way). If a non-obvious implementation detail needs explaining, put a short comment at that spot inside the function body.
- Keep doc comments short. Don't repeat what the signature already states.

## Principles & Guidelines

- The library is pre-release. Therefore, breaking changes are explicitly allowed and architectural improvements are encouraged.
