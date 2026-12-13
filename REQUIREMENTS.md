# Initial acceptance criteria

- Implement RV64I integer, memory, control-flow, fence, and environment operations with a single-hart execution model. Reject encodings outside the supported profile.
- Preserve x0 and faulting PC. Validate alignment and permissions before publishing instruction effects. Bound instruction count, image size, mapped bytes and output.
- Load little-endian RV64 static ET_EXEC files with validated program headers and an executable file-backed entry. Run freestanding fixtures that exercise code, data, and BSS.
- Restrict guest syscalls to captured output and exit. Keep the guest address space inside owned host buffers.
- Verify all instruction families, decoder and loader robustness, deterministic traces, and interpreter versus block backend parity. Use an independent reference where available, and record coverage and limitations.
- Build and test offline from the checkout with installed tools. Record actual measurements, storage and checkpoint status.
