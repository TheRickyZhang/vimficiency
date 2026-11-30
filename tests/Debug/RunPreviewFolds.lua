-- Prints a journal run's preview keys.
--   nvim --headless -u NONE -i NONE --cmd 'set rtp^=.' -l tests/Debug/RunPreviewFolds.lua <file.vfj> <window_size> <last_atom>
local query = require("vimficiency.stats.query")
local render = require("vimficiency.stats.render")
local row = {
  id = { run = "journal", journal = { file = arg[1], window_size = tonumber(arg[2]), last_atom = tonumber(arg[3]) } },
  user_keys = "", best_seq = "", outcome = "scored",
}
local detail, err = query.run(row)
local recording = assert(detail and detail.recording, err)
local seq = require("vimficiency.ffi.sequence")
local before = recording.mode
for _, step in ipairs(recording.steps) do
  local parts, e = seq.tokenize_sequence(step.typed or step.keys, before == "n", step.typed and step.keys or nil, step.fold_offsets)
  print(before, step.mode, vim.inspect(step.keys), vim.inspect(step.typed), e or #parts)
  before = step.mode
end
for i, line in ipairs(render.run_preview(row, detail, nil, 140).lines) do
  if i > 3 then break end
  print(line)
end
vim.cmd("qa!")
