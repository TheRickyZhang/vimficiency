-- Decodes every session under <dir> and counts the folds View would show.
--   nvim --headless -u NONE -i NONE --cmd 'set rtp^=.' -l tests/Debug/InsertFoldSessionCheck.lua <dir>
local disk = require("vimficiency.session.disk")
local pool = require("vimficiency.simulate.pool")
local files, invalid, folded, spans = 0, 0, 0, 0
for _, path in ipairs(vim.fn.glob(arg[1] .. "/*/*.json", false, true)) do
  files = files + 1
  local data, err = disk.decode(table.concat(vim.fn.readfile(path, "b"), "\n"))
  if not data then
    invalid = invalid + 1
    print(path, err)
  elseif data.recording then
    local any = false
    for _, step in ipairs(data.recording.steps) do any = any or step.fold_offsets ~= nil end
    if any then
      folded = folded + 1
      local built = pool.build({ user = { recording = data.recording, cost = "" }, suggestions = {} }, data.lines)
      for _, token in ipairs(built.user.tokens) do
        for _, part in ipairs(token.recorded_parts or {}) do
          for _, span in ipairs(part.insert_parts or {}) do spans = spans + (span.fold and 1 or 0) end
        end
      end
    end
  end
end
print(("files=%d invalid=%d with_folds=%d fold_markers=%d"):format(files, invalid, folded, spans))
vim.cmd("qa!")
