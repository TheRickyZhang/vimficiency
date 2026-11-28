-- Validators for the structured config blocks. The shape itself is declared in config/init.lua.

local alias_mod = require("vimficiency.session.alias")

local M = {}

local WATCH_DEFAULTS = {
  cooldown_ms = 5000,
}

local function expect_table(path, value)
  if type(value) ~= "table" then
    error(path .. " must be a table, got " .. type(value), 0)
  end
end

local function expect_exact_keys(path, value, allowed)
  for key in pairs(value) do
    if not allowed[key] then
      error(string.format("%s: unknown key '%s'", path, tostring(key)), 0)
    end
  end
end

local function expect_positive_number(path, value)
  if type(value) ~= "number" or not (value > 0 and value < math.huge) then
    error(path .. " must be a positive number", 0)
  end
end

local function expect_non_negative_number(path, value)
  if type(value) ~= "number" or not (value >= 0 and value < math.huge) then
    error(path .. " must be a non-negative number", 0)
  end
end

local function expect_positive_integer(path, value)
  if type(value) ~= "number" or value <= 0 or value % 1 ~= 0 then
    error(path .. " must be a positive integer", 0)
  end
end

function M.scalar_settings(config)
  for _, key in ipairs({ "RESULTS_CALCULATED", "RESULTS_SAVED", "SLICE_PADDING",
    "MAX_SEARCH_LINES", "KEY_SESSION_CAPACITY" }) do
    local value = config[key]
    local minimum = key == "RESULTS_CALCULATED" and 1 or 0
    if type(value) ~= "number" or value % 1 ~= 0 or value < minimum or value > 2147483647 then
      error(key .. " must be an integer between " .. minimum .. " and 2147483647", 0)
    end
  end
  expect_non_negative_number("MAX_RETENTION_SECONDS", config.MAX_RETENTION_SECONDS)
  expect_non_negative_number("MANUAL_IDLE_TIMEOUT_SECONDS", config.MANUAL_IDLE_TIMEOUT_SECONDS)
  expect_table("view", config.view)
  expect_exact_keys("view", config.view, { include_user_sequence = true, window_count = true })
  if type(config.view.include_user_sequence) ~= "boolean" then error("view.include_user_sequence must be a boolean", 0) end
  local count = config.view.window_count
  if type(count) ~= "number" or count % 1 ~= 0 or count < 1 or count > 4 then
    error("view.window_count must be an integer from 1 to 4", 0)
  end
  expect_table("sequence_display", config.sequence_display)
  expect_exact_keys("sequence_display", config.sequence_display, { tokenize = true, sectionize = true })
  for key, value in pairs(config.sequence_display) do
    if type(value) ~= "boolean" then error("sequence_display." .. key .. " must be a boolean", 0) end
  end
end

local function expect_recall_alias(path, value)
  if type(value) ~= "string" or not alias_mod.is_recall(value) then
    error(path .. " must be a recall alias (digits, e.g. '50', or digits+s, e.g. '3s')", 0)
  end
end

local function normalize_idle_trigger(path, value)
  expect_table(path, value)
  expect_exact_keys(path, value, { ms = true, window = true })
  expect_positive_number(path .. ".ms", value.ms)
  expect_recall_alias(path .. ".window", value.window)
  return value
end

local function normalize_keys_trigger(path, value)
  expect_table(path, value)
  expect_exact_keys(path, value, { every = true })
  expect_positive_integer(path .. ".every", value.every)
  return value
end

local function normalize_cost_trigger(path, value)
  expect_table(path, value)
  expect_exact_keys(path, value, { m = true, b = true, ms = true, window = true })
  expect_positive_number(path .. ".m", value.m)
  expect_non_negative_number(path .. ".b", value.b)
  expect_positive_number(path .. ".ms", value.ms)
  expect_recall_alias(path .. ".window", value.window)
  return value
end

function M.normalize_watch(raw)
  if raw == nil or raw == false then
    return false
  end

  expect_table("watch", raw)
  expect_exact_keys("watch", raw, { idle = true, cooldown_ms = true })

  local merged = vim.tbl_deep_extend("force", vim.deepcopy(WATCH_DEFAULTS), raw)
  if raw.idle == nil then
    error("watch.idle must be provided when watch is configured", 0)
  end

  expect_table("watch.idle", merged.idle)
  if merged.idle.window ~= nil then
    error(
      "watch.idle.window is not allowed (watch starts manually; no window to scope). " ..
      "Use auto_suggest if you want window-scoped idle triggers.",
      0
    )
  end
  expect_exact_keys("watch.idle", merged.idle, { ms = true })
  expect_positive_number("watch.idle.ms", merged.idle.ms)
  expect_non_negative_number("watch.cooldown_ms", merged.cooldown_ms)
  return merged
end

function M.normalize_auto_suggest(raw, defaults)
  if raw == nil then
    return vim.deepcopy(defaults)
  end
  -- Master off switch — documented in the ADR as the way to disable
  -- auto_suggest entirely without removing the (future) defaults.
  if raw == false then
    return false
  end

  expect_table("auto_suggest", raw)
  expect_exact_keys("auto_suggest", raw, {
    idle = true,
    keys = true,
    cost = true,
    default_cost = true,
    cooldown_ms = true,
    notif_cooldown_ms = true,
    compute_deadline_ms = true,
  })

  local merged = vim.tbl_deep_extend("force", vim.deepcopy(defaults), raw)
  local trigger_count = 0

  if merged.idle ~= nil then
    normalize_idle_trigger("auto_suggest.idle", merged.idle)
    trigger_count = trigger_count + 1
  end
  if merged.keys ~= nil then
    normalize_keys_trigger("auto_suggest.keys", merged.keys)
    trigger_count = trigger_count + 1
  end
  if merged.cost ~= nil then
    normalize_cost_trigger("auto_suggest.cost", merged.cost)
    trigger_count = trigger_count + 1
  end

  -- Fallback gate for on-demand `:Vimfy suggest on`; always present from
  -- defaults. Same shape as a cost trigger, but it is not a startup trigger,
  -- so it does not satisfy the requirement below.
  normalize_cost_trigger("auto_suggest.default_cost", merged.default_cost)

  if trigger_count == 0 and raw.default_cost == nil then
    error("auto_suggest must configure at least one trigger (idle/keys/cost). " ..
      "For on-demand use, run `:Vimfy suggest on` with no block; to tune that " ..
      "gate, set auto_suggest.default_cost.", 0)
  end

  expect_non_negative_number("auto_suggest.cooldown_ms", merged.cooldown_ms)
  expect_non_negative_number("auto_suggest.notif_cooldown_ms", merged.notif_cooldown_ms)
  expect_non_negative_number("auto_suggest.compute_deadline_ms", merged.compute_deadline_ms)
  return merged
end

--- `merged` is the user block already laid over the defaults.
---@param merged any
---@return { save: boolean }
function M.normalize_sessions(merged)
  expect_table("sessions", merged)
  expect_exact_keys("sessions", merged, { save = true })
  if type(merged.save) ~= "boolean" then
    error("sessions.save must be a boolean", 0)
  end
  return merged
end

--- `merged` is the user block already laid over the defaults.
---@param merged any
---@return { enabled: boolean, snapshot_every: integer, keep_days: integer, sampling: { auto: boolean, window_sizes: integer[], deadline_ms: integer, idle_gap_ms: integer } }
function M.normalize_journal(merged)
  expect_table("journal", merged)
  expect_exact_keys("journal", merged,
    { enabled = true, snapshot_every = true, keep_days = true, sampling = true })
  if type(merged.enabled) ~= "boolean" then
    error("journal.enabled must be a boolean", 0)
  end
  expect_positive_integer("journal.snapshot_every", merged.snapshot_every)
  expect_positive_integer("journal.keep_days", merged.keep_days)

  local sampling = merged.sampling
  expect_table("journal.sampling", sampling)
  expect_exact_keys("journal.sampling", sampling,
    { auto = true, window_sizes = true, deadline_ms = true, idle_gap_ms = true })
  if type(sampling.auto) ~= "boolean" then
    error("journal.sampling.auto must be a boolean", 0)
  end
  if not vim.islist(sampling.window_sizes) or #sampling.window_sizes == 0 then
    error("journal.sampling.window_sizes must be a non-empty list", 0)
  end
  for i, size in ipairs(sampling.window_sizes) do
    expect_positive_integer(string.format("journal.sampling.window_sizes[%d]", i), size)
  end
  if sampling.deadline_ms ~= 0 then
    expect_positive_integer("journal.sampling.deadline_ms", sampling.deadline_ms)
  end
  expect_positive_integer("journal.sampling.idle_gap_ms", sampling.idle_gap_ms)
  return merged
end

--- `merged` is the user block already laid over the defaults.
---@param merged any
---@return { weight: "effort"|"uniform" }
function M.normalize_stats(merged)
  expect_table("stats", merged)
  expect_exact_keys("stats", merged, { weight = true })
  if merged.weight ~= "effort" and merged.weight ~= "uniform" then
    error("stats.weight must be \"effort\" or \"uniform\", got " .. vim.inspect(merged.weight), 0)
  end
  return merged
end

---@class VF.Ui.Preferences
---@field selection_color string
---@field selection_strength integer

---@param value string
---@return integer?
function M.selection_color_rgb(value)
  local rgb = vim.api.nvim_get_color_by_name(value)
  if rgb >= 0 then return rgb end
end

---@param value string
---@return "Visual"|"IncSearch"|nil
function M.selection_color_group(value)
  local name = value:lower()
  if name == "colorscheme" then return "Visual" end
  if name == "incsearch" then return "IncSearch" end
end

---@param value any
---@return boolean
function M.is_selection_color(value)
  return type(value) == "string" and (M.selection_color_group(value) ~= nil or M.selection_color_rgb(value) ~= nil)
end

---@param value any
---@return boolean
function M.is_selection_strength(value)
  return type(value) == "number" and value >= 0 and value <= 100 and value % 1 == 0
end

---@param merged any
---@return VF.Ui.Preferences
function M.normalize_ui(merged)
  expect_table("ui", merged)
  expect_exact_keys("ui", merged, { selection_color = true, selection_strength = true, selection_outline = true })
  if not M.is_selection_color(merged.selection_color) then
    error('ui.selection_color must be "colorscheme", "IncSearch", a Neovim color name, or a #RRGGBB color', 0)
  end
  if not M.is_selection_strength(merged.selection_strength) then
    error("ui.selection_strength must be an integer from 0 to 100", 0)
  end
  merged.selection_outline = nil
  return merged
end

local LOSSY_MAPPINGS_MODES ={ drop = true, warn = true, allow = true }

---@param raw any
---@return "drop"|"warn"|"allow"
function M.normalize_lossy_mappings(raw)
  if not LOSSY_MAPPINGS_MODES[raw] then
    error("lossy_mappings must be \"drop\", \"warn\", or \"allow\", got " .. vim.inspect(raw), 0)
  end
  return raw
end

return M
