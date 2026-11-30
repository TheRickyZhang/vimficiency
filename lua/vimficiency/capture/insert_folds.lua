local api = vim.api
local M = {}

local attached = {}
local region
local offsets

function M.leave()
  region = nil
end

function M.take()
  local result = offsets
  offsets, region = nil, nil
  return result
end

local function attach(buf)
  if attached[buf] then return end
  attached[buf] = api.nvim_buf_attach(buf, false, {
    on_lines = function(_, _, _, first, last, new_last)
      if not region or region.buf ~= buf then
        attached[buf] = nil
        return true
      end
      if first < region.first or last > region.last then
        region = nil
      else
        region.last = region.last + new_last - last
      end
    end,
    on_reload = function()
      if region and region.buf == buf then region = nil end
    end,
    on_detach = function()
      attached[buf] = nil
      if region and region.buf == buf then region = nil end
    end,
  })
end

--- At SafeState, on_lines vouches for all text outside this changing slice.
function M.observe(buf, win, offset)
  local cursor = api.nvim_win_get_cursor(win)
  local row = cursor[1] - 1
  if not region or region.buf ~= buf or region.win ~= win or row < region.first or row >= region.last then
    attach(buf)
    if not attached[buf] then return end
    region = { buf = buf, win = win, first = row, last = row + 1, seen = {}, bytes = 0 }
  end
  if region.offset == offset then return end
  region.offset = offset
  local size = api.nvim_buf_get_offset(buf, region.last) - api.nvim_buf_get_offset(buf, region.first)
  if size < 0 or size > 8192 then
    region = nil
    return
  end
  -- Buffer lines cannot contain LF; the separator preserves empty lines as well.
  local state = ("%d:%d:%d:"):format(row, cursor[2], region.last)
    .. table.concat(api.nvim_buf_get_lines(buf, region.first, region.last, true), "\n")
  local begin = region.seen[state]
  if not begin then
    if region.bytes > 262144 then region.seen, region.bytes = {}, 0 end
    region.seen[state] = offset
    region.bytes = region.bytes + #state + 64
    return
  end
  offsets = offsets or {}
  local keep = #offsets
  while keep > 0 and offsets[keep - 1] >= begin do keep = keep - 2 end
  if keep > 0 and offsets[keep] > begin then return end
  for i = #offsets, keep + 3, -1 do offsets[i] = nil end
  offsets[keep + 1], offsets[keep + 2] = begin, offset
end

return M
