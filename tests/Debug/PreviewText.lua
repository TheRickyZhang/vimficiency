-- nvim --headless -u NONE -i NONE --cmd 'set rtp^=.' -l tests/Debug/PreviewText.lua
local d = require("vimficiency.ffi.display")
for _, t in ipairs({ "Instead of", "a<b", "x<BS>", "Instead<Space>of" }) do
  print(vim.inspect(t), vim.inspect(d.sequence_display_typed_text(t, true)), vim.inspect(d.sequence_display_typed_text(t, false)))
end
local seq = require("vimficiency.ffi.sequence")
local parts = seq.tokenize_sequence("o<NL><BS><Esc>kVjcab<Space>c<Esc>", true, nil, { 1, 9 })
for _, p in ipairs(parts) do print(p.kind, vim.inspect(p.text), vim.inspect(p.insert_parts)) end
