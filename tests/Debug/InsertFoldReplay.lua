-- Replays the edits InsertFoldBackfill.Candidates lists through capture's own
-- `insert_folds`, as if each key were typed. `<Ignore>` before each key keeps
-- Neovim from inserting a run of characters at once, so each is where capture's
-- SafeState observation would be. Folds are kept only for a replay that ends on
-- the recorded state. See tests/Debug/InsertFoldBackfill.cpp.
--   nvim --headless -u NONE -i NONE --cmd 'set rtp^=. shell=/bin/false' -l tests/Debug/InsertFoldReplay.lua <dir>
local api = vim.api
local insert_folds = require("vimficiency.capture.insert_folds")

local dir = assert(arg[1], "usage: -l InsertFoldReplay.lua <dir>")
local candidates = vim.json.decode(table.concat(vim.fn.readfile(dir .. "/candidates.json", "b"), "\n"))
-- VIMFY_ONLY=<file name>:<atom or step> replays that edit alone and prints how it ends.
local only = vim.env.VIMFY_ONLY
if only then
  local name, atom = only:match("^(.*):(%d+)$")
  candidates = vim.tbl_filter(function(edit)
    return edit.file:sub(-#name) == name and (edit.atom or edit.step) == tonumber(atom)
  end, candidates)
end
local IGNORE = vim.keycode("<Ignore>")
local ns = api.nvim_create_namespace("vimfy_insert_fold_replay")

local buf = api.nvim_create_buf(false, true)
api.nvim_set_current_buf(buf)
local win = api.nvim_get_current_win()

---@param edit table
local function reset(edit)
  api.nvim_feedkeys(vim.keycode("<C-\\><C-n>"), "nx", false)
  vim.cmd("silent! only")
  api.nvim_set_current_win(win)
  api.nvim_win_set_buf(win, buf)
  for name, value in pairs(edit.indent ~= vim.NIL and edit.indent or {}) do vim.bo[buf][name] = value end
  api.nvim_buf_set_lines(buf, 0, -1, true, edit.from.lines)
  api.nvim_win_set_cursor(win, { edit.from.row + 1, edit.from.col })
end

--- Feeds `keys` with `<Ignore>` before each, calling `on_ignore(i)` there, as
--- key i is next. `on_key` can't count keys itself: Neovim reports `C` as `c$`.
---@return string[] modes  # The mode as each key is next
local function feed(keys, on_ignore)
  local index, modes = 0, {}
  vim.on_key(function(key)
    if key ~= IGNORE then return end
    index = index + 1
    modes[index] = api.nvim_get_mode().mode
    if on_ignore then on_ignore(index) end
  end, ns)
  api.nvim_feedkeys(api.nvim_replace_termcodes("<Ignore>" .. table.concat(keys, "<Ignore>"), true, true, true), "nx", false)
  vim.on_key(nil, ns)
  return modes
end

--- The first run of keys read in Insert mode.
---@return integer|nil first
---@return integer|nil last
local function insert_run(edit, keys)
  reset(edit)
  local modes = feed(keys)
  local first, last
  for i = 1, #modes do
    if modes[i] == "i" then
      if first and last ~= i - 1 then break end
      first, last = first or i, i
    end
  end
  return first, last
end

-- Whether any variant of the current edit reached Insert mode.
local entered
---@return integer[]|nil folds  # Half-open byte pairs in the pressed keys
---@return boolean verified
local function replay(edit, variant)
  local keys = variant.keys
  local first, last = insert_run(edit, keys)
  if not first then return nil, false end
  if variant.mappings then
    -- Mappings apply before the insert; inside it the keys are typed text.
    keys = vim.list_slice(keys)
    for i = 1, first - 1 do keys[i] = variant.mappings[keys[i]] or keys[i] end
    local mapped_first, mapped_last = insert_run(edit, keys)
    if mapped_first ~= first or mapped_last ~= last then return nil, false end
  end
  entered = true

  reset(edit)
  insert_folds.take()
  local modes = feed(keys, function(index)
    if api.nvim_get_mode().mode == "i" then
      insert_folds.observe(buf, win, variant.offsets[index])
    else
      insert_folds.leave()
    end
  end)
  local folds = insert_folds.take()
  if only then
    print("keys", table.concat(keys), "insert keys", first, last, "read", #modes, #keys)
    print("mode", api.nvim_get_mode().mode, "cursor", vim.inspect(api.nvim_win_get_cursor(win)), "want", edit.to.row + 1, edit.to.col)
    local got, want = api.nvim_buf_get_lines(buf, 0, -1, true), edit.to.lines
    for i = 1, math.max(#got, #want) do
      if got[i] ~= want[i] then print("line", i, vim.inspect(got[i]), vim.inspect(want[i])) end
    end
    print("folds", vim.inspect(folds))
  end
  local verified = #modes == #keys and api.nvim_get_mode().mode == "n" and api.nvim_get_current_win() == win
    and vim.deep_equal(api.nvim_win_get_cursor(win), { edit.to.row + 1, edit.to.col })
    and vim.deep_equal(api.nvim_buf_get_lines(buf, 0, -1, true), edit.to.lines)
  return folds, verified
end

local found, inserts, verified, by_variant = {}, 0, 0, {}
local agree, disagree = 0, 0
for _, edit in ipairs(candidates) do
  entered = false
  for _, variant in ipairs(edit.variants) do
    local folds, ok = replay(edit, variant)
    if ok then
      verified = verified + 1
      if edit.stored then
        if vim.deep_equal(folds, edit.stored) then
          agree = agree + 1
        else
          disagree = disagree + 1
          print("DISAGREE", edit.file, edit.atom or edit.step, edit.typed, vim.inspect(edit.stored), vim.inspect(folds))
        end
      end
      if folds then
        found[#found + 1] = { file = edit.file, atom = edit.atom, step = edit.step, offsets = folds }
        by_variant[variant.source] = (by_variant[variant.source] or 0) + 1
      end
      break
    end
  end
  if entered then inserts = inserts + 1 end
end

local out = assert(io.open(dir .. "/folds.json", "wb"))
out:write(vim.json.encode(found))
out:close()
print(("candidates=%d with an insert=%d verified=%d folded=%d, by source %s"):format(#candidates, inserts, verified, #found, vim.inspect(by_variant)))
if agree + disagree > 0 then print(("stored folds: agree=%d disagree=%d"):format(agree, disagree)) end
vim.cmd("qa!")
