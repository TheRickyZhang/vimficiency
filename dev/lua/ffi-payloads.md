# FFI payloads

Bootstrap exports let Lua load the descriptor before it can decode messages. For the remaining exports, use the request and result messages named beside the declaration. [C ABI](../../src/LuaExports/Api.def) · [Schemas](../../src/LuaExports/proto/) · [Codec](../../lua/vimficiency/ffi/core.lua)

## Changing a message

Choose `bytes` for buffer text and key sequences because Neovim can supply invalid UTF-8. Use `optional` wherever absence has a different meaning from zero. Lua's `pb.encode` silently drops unknown keys, so send requests through `core.call` or `core.encode`.

The LuaLS result types are hand-written. Exercise a renamed field through the real library and read it at its Lua use site. A valid protobuf can still leave that caller reading `nil`. [Analyze integration tests](../../tests/lua/ffi_analyze.lua) · [Explore integration tests](../../tests/lua/explore/)

Return a recoverable error for bad input or a stale handle. An exception crossing into LuaJIT can terminate Neovim. Use the guards for synchronous exports and the existing worker/poll error path for asynchronous ones. [Export guards](../../src/LuaExports/Common.cppm) · [Worker](../../src/LuaExports/AsyncJob.cppm)

## Build

Upgrade the pinned protoc and lite runtime together. The generated code requires the matching runtime. Include generated headers in implementation files before `import std.compat` to keep their standard headers out of module interfaces. [Build configuration](../../CMakeLists.txt)
