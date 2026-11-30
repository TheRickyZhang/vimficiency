-- How CmdAtom reports a Visual-line change with j mapped to gj.
--   nvim --clean --headless -c 'luafile tests/Debug/VisualChangeAtom.lua'
vim.keymap.set({ "n", "x" }, "j", "gj")
vim.keymap.set({ "n", "x" }, "k", "gk")
vim.api.nvim_buf_set_lines(0, 0, -1, true, { "one", "two", "three", "four" })
vim.api.nvim_win_set_cursor(0, { 2, 0 })
local out = {}
vim.api.nvim_create_autocmd("CmdAtom", { callback = function(ev)
  local d = ev.data
  out[#out + 1] = ("type=%s keys=%s lhs=%s"):format(d.type, d.keys and vim.fn.keytrans(d.keys) or "nil",
    d.lhs and vim.fn.keytrans(d.lhs) or "nil")
end })
vim.api.nvim_input("kVjcab<BS><BS>new<Esc>")
vim.defer_fn(function()
  for _, line in ipairs(out) do print(line) end
  print(vim.inspect(vim.api.nvim_buf_get_lines(0, 0, -1, true)))
  vim.cmd("qa!")
end, 200)
