-- Types a Visual-line change one key at a time under the real config and logs CmdAtom.
--   nvim --headless <file> -c 'luafile tests/Debug/VisualChangeRealConfig.lua'
local out = {}
vim.api.nvim_create_autocmd("CmdAtom", { callback = function(ev)
  local d = ev.data
  out[#out + 1] = ("type=%s keys=%s lhs=%s"):format(d.type, d.keys and vim.fn.keytrans(d.keys) or "nil",
    d.lhs and vim.fn.keytrans(d.lhs) or "nil")
end })
local keys = { "j", "k", "V", "j", "c", "r", "e", "<BS>", "<BS>", "w", "e", "<Esc>" }
local i = 0
local function step()
  i = i + 1
  if i <= #keys then
    vim.api.nvim_input(keys[i])
    vim.defer_fn(step, 60)
    return
  end
  vim.defer_fn(function()
    for _, line in ipairs(out) do print(line) end
    print(vim.inspect(vim.api.nvim_buf_get_lines(0, 0, -1, true)))
    for lhs, desc in pairs({ V = "x", j = "x", c = "x" }) do
      local m = vim.fn.maparg(lhs, desc, false, true)
      print(lhs, m.lhs and (m.rhs or tostring(m.callback)) or "unmapped", m.desc or "")
    end
    vim.cmd("qa!")
  end, 500)
end
vim.defer_fn(step, 1500)
