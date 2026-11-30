-- nvim --headless -u NONE -i NONE -c 'luafile tests/Debug/InsertFoldCapture.lua'
vim.opt.rtp:prepend(".")
local api = vim.api
local ns = api.nvim_create_namespace("vimfy_debug_insert_fold")
local co
local function resume()
  local ok, err = coroutine.resume(co)
  if not ok then
    io.stderr:write(tostring(err) .. "\n")
    vim.cmd("cquit 1")
  end
end

local function pause()
  vim.defer_fn(resume, 10)
  coroutine.yield()
end

local function reset(lines)
  api.nvim_set_current_buf(api.nvim_create_buf(false, true))
  api.nvim_buf_set_lines(0, 0, -1, false, lines)
end

local function check_input(inputs, mapped)
  reset({ "seed" })
  if mapped then vim.keymap.set("i", "Q", "each", { buffer = true }) end
  local log, settled = {}, {}
  local autocmd = api.nvim_create_autocmd("SafeState", {
    callback = function()
      if api.nvim_get_mode().mode == "i" then
        local state = { api.nvim_win_get_cursor(0), api.nvim_buf_get_lines(0, 0, -1, false) }
        settled[#settled + 1] = { #log, state }
      end
    end,
  })
  vim.on_key(function(key, typed)
    if typed == "" then return end
    local pos = api.nvim_win_get_cursor(0)
    local state = { api.nvim_get_mode().mode, pos, api.nvim_buf_get_lines(0, 0, -1, false) }
    log[#log + 1] = { typed = vim.fn.keytrans(typed), key = vim.fn.keytrans(key), state = state }
  end, ns)
  for _, input in ipairs(inputs) do
    api.nvim_input(input)
    pause()
  end
  vim.on_key(nil, ns)
  api.nvim_del_autocmd(autocmd)
  local first_seen = {}
  for _, mark in ipairs(settled) do
    local offset, state = mark[1], vim.json.encode(mark[2])
    if first_seen[state] and offset > first_seen[state] then
      print(("settled return after keys %d..%d"):format(first_seen[state] + 1, offset))
    else
      first_seen[state] = offset
    end
  end
  print("settled insert boundaries", #settled)
  for _, item in ipairs(log) do
    print(item.typed, item.key, vim.json.encode(item.state))
  end
end

local function benchmark(height)
  reset(vim.fn["repeat"]({ string.rep("a", 80) }, height))
  local folds = require("vimficiency.capture.insert_folds")
  local buf, win = api.nvim_get_current_buf(), api.nvim_get_current_win()
  local samples = {}
  for i = 1, 2000 do
    api.nvim_buf_set_lines(buf, 0, 1, false, { string.rep("a", 80) .. tostring(i % 40) })
    local start = vim.uv.hrtime()
    folds.observe(buf, win, i)
    samples[i] = (vim.uv.hrtime() - start) / 1000
  end
  folds.take()
  table.sort(samples)
  print(("lines=%d observations=%d median=%.1fus p95=%.1fus"):format(height, #samples, samples[1000], samples[1900]))
end

co = coroutine.create(function()
  print("spaced")
  check_input({ "o", "<CR>", "<BS>", "e", "a", "c", "h", "<C-w>", "<Esc>" })
  print("queued")
  check_input({ "o<CR><BS>each<C-w><Esc>" })
  print("mapped")
  check_input({ "oQ<C-w><Esc>" }, true)
  for _, height in ipairs({ 100, 10000 }) do
    benchmark(height)
  end
  vim.cmd("qa!")
end)
vim.schedule(resume)
