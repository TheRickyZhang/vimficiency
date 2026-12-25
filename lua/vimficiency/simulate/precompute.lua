local util = require("vimficiency.util")
local M = {}

---@class VF.Replay.Request
---@field root string?
---@field sequences table<integer, VF.Sequence.Token[]>
---@field lines string[]
---@field row integer
---@field col integer
---@field indent? VF.IndentOptions
---@field screen? VF.ScreenLayout
---@field start_curswant? integer
---@field window_height integer
---@field scroll_amount integer

---@class VF.Replay.Result
---@field states VF.Replay.Snapshot[]
---@field failed_change integer?

local jobs = {}
local insert_text_keys = {
  ["<lt>"] = true, ["<Space>"] = true, ["<BS>"] = true, ["<Tab>"] = true, ["<CR>"] = true,
}

function M.cancel()
  for job in pairs(jobs) do
    if not job:is_closing() then job:kill("sigterm") end
  end
  jobs = {}
end

vim.api.nvim_create_autocmd("VimLeavePre", {
  group = vim.api.nvim_create_augroup("vimfy_replay_precompute", { clear = true }),
  callback = M.cancel,
})

---@param tokens VF.Sequence.Token[]
local function needs_fresh_history(tokens)
  for _, token in ipairs(tokens) do
    local command = token.parts and token.parts[1].text or token.text
    if command:match("^%d*%.$") or command:match("^%d*[dc]?[;,]$") then return true end
    for _, part in ipairs(token.parts or {}) do
      if part.kind == "typed" then
        -- Insert controls can read registers, repeat the last insertion or enter Normal mode.
        local keys = vim.api.nvim_replace_termcodes(part.text, true, true, true)
        for key in vim.fn.keytrans(keys):gmatch("<[^>]+>") do
          if not insert_text_keys[key] then return true end
        end
      end
    end
  end
  return false
end

---@param request VF.Replay.Request
---@param on_done fun(results: VF.Replay.Result[])
function M.batch(request, on_done)
  request.root = util.find_plugin_root()
  local probe = request.root .. "/lua/vimficiency/simulate/probe.lua"
  local remaining = #request.sequences
  local results = {}

  local function launch(sequences)
    local payload = vim.tbl_extend("force", request, { sequences = sequences })
    local job
    job = vim.system({ vim.v.progpath, "--headless", "-u", "NONE", "-i", "NONE", "-n", "-S", probe },
      { stdin = vim.mpack.encode(payload) }, vim.schedule_wrap(util.entry(function(result)
        if not jobs[job] then return end
        jobs[job] = nil
        if result.code ~= 0 then error("vimfy precompute failed: " .. result.stderr, 0) end
        for index, snapshots in pairs(vim.mpack.decode(result.stdout)) do
          results[index] = snapshots
          remaining = remaining - 1
        end
        if remaining == 0 then on_done(results) end
      end)))
    jobs[job] = true
  end

  local shared = {}
  for i, tokens in ipairs(request.sequences) do
    if needs_fresh_history(tokens) then
      launch({ [i] = tokens })
    else
      shared[i] = tokens
    end
  end
  if next(shared) then launch(shared) end
end

return M
