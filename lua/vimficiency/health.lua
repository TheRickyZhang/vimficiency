local M = {}

function M.check()
  vim.health.start("vimficiency")

  if require("vimficiency.util").has_cmd_atom() then
    vim.health.ok("Neovim supports CmdAtom capture")
  else
    vim.health.error("This Neovim lacks the CmdAtom event required for session capture")
  end

  local ok, core = pcall(require, "vimficiency.ffi.core")
  if not ok then
    vim.health.error("native library failed to load:\n" .. tostring(core), {
      "Run `:Lazy build vimficiency`, or `./scripts/install.sh` in the plugin directory",
      "See :help vimficiency-troubleshooting",
    })
    return
  end
  vim.health.ok(string.format("native library %s loaded from %s",
    core.version_string(), core.lib_path))
  vim.health.ok("ABI hash matches src/LuaExports/Api.def")

  local scorer = vim.fs.joinpath(vim.fs.dirname(core.lib_path), "vimfy_journal")
  if vim.fn.executable(scorer) == 1 then
    vim.health.ok("journal scorer found at " .. scorer)
  else
    vim.health.warn("journal scorer not found at " .. scorer .. "; `:Vimfy stats` cannot score the journal", {
      "Run `:Lazy build vimficiency`, or `./scripts/install.sh` in the plugin directory",
    })
  end

  if vim.fn.exists(":Vimfy") == 2 then
    vim.health.ok("setup() has run; `:Vimfy` is defined")
  else
    vim.health.warn("setup() has not run", {
      "Add `require('vimficiency').setup()` to your config",
    })
  end
end

return M
