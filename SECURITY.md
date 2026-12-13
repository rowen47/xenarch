# Threat model

The supported operating model is a trusted local developer running controlled or explicitly trusted guests. Guest addresses, binary metadata, instruction encodings and syscall arguments must still be treated as potentially invalid. The engine keeps guest memory in owned host buffers. It checks arithmetic ranges and permissions before reading, writing or fetching. The initial image cannot map writable executable bytes. The syscall allowlist captures output and signals process exit through a typed result, with no guest access to host files, sockets or arbitrary descriptors.

File size, program-header count, guest mapping size, retired instructions and captured output have limits. A caller can set high instruction limits, and the trace stream grows with attempted instructions. Captured guest output can contain arbitrary bytes, including terminal control characters. The caller controls where those bytes are shown.

The C++ core shares the host process and has no audited isolation boundary. Bugs in parsing, memory or execution can affect that process. Host allocation, trace streams, CLI paths and external reference processes lie outside guest architectural state. Native code generation, host syscall passthrough and concurrency would require a new review of confinement and resource limits.
