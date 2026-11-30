local sim = require("vimficiency.simulate")

-- `_debug_tokenize_for_animation` returns VF.Sequence.Token[] after the
-- metadata-across-FFI refactor. Tests over kinded output: assert both
-- the concatenated token texts (split shape) AND the per-token kinds
-- (the classifier-via-metadata guarantee).

---@param seq string
---@param expected_texts string   -- pipe-delimited, matches the concat pattern
---@param expected_kinds string   -- pipe-delimited, same length
local function assert_tokenization(seq, expected_texts, expected_kinds)
  local tokens = sim._debug_tokenize_for_animation(seq)
  local texts, kinds = {}, {}
  for _, t in ipairs(tokens) do
    texts[#texts + 1] = t.text
    kinds[#kinds + 1] = t.kind
  end
  assert_eq(table.concat(texts, "|"), expected_texts, "texts for seq " .. seq)
  assert_eq(table.concat(kinds, "|"), expected_kinds, "kinds for seq " .. seq)
end

test("simulate tokenization emits replay-safe command steps", function()
  assert_tokenization(
    "jf;i<BS>3<Esc><Space>ve",
    "j|f;|i<BS>3<Esc>|<Space>|v|e",
    "movement|movement|change|movement|visual|movement")

  assert_tokenization(
    "3wfa;ww",
    "3w|fa|;|w|w",
    "movement|movement|movement|movement|movement")

  assert_tokenization(
    "f;;",
    "f;|;",
    "movement|movement")

  assert_tokenization(
    "<Space>ww",
    "<Space>|w|w",
    "movement|movement|movement")

  assert_tokenization(
    "Axyz<Esc>",
    "Axyz<Esc>",
    "change")

  assert_tokenization(
    "A2<Space>*<Space>i<Esc>",
    "A2<Space>*<Space>i<Esc>",
    "change")

  assert_tokenization(
    "Afoo<CR>bar<Esc>",
    "Afoo<CR>bar<Esc>",
    "change")
end)

test("replay errors show whole keys and identify incomplete notation", function()
  for _, case in ipairs({
    { "Vy", 'unrecognized key "y" at byte 2 of "Vy"' },
    { "w<F12>", 'unrecognized key "<F12>" at byte 2 of "w<F12>"' },
    { "w<F12", 'incomplete special key "<F12" at byte 2 of "w<F12"' },
    { "wé", 'unrecognized key "é" at byte 2 of "wé"' },
  }) do
    local tokens = sim._debug_tokenize_for_animation(case[1])
    assert_eq(tokens[1].error, case[2])
  end
end)

test("simulate tokenization keeps a multibyte insert in one step", function()
  assert_tokenization("iabc界é<Esc>", "iabc界é<Esc>", "change")
end)

test("simulate tokenization preserves NUL bytes in typed text", function()
  local nul = string.char(0)
  local tokens = sim._debug_tokenize_for_animation("i" .. nul .. "x<Esc>")

  assert_eq(#tokens, 1)
  assert_eq(tokens[1].text, "i" .. nul .. "x<Esc>")
  assert_eq(tokens[1].kind, "change")
end)

test("insert labels continue past 30 with one warning per View", function()
  local build = require("vimficiency.simulate.pool").build
  local suggestions = {}
  for i = 1, 30 do suggestions[i] = { seq = "ival" .. i .. "<Esc>" } end
  suggestions[31] = suggestions[1]
  local warnings = {}
  local notify = vim.notify
  ---@diagnostic disable-next-line: duplicate-set-field
  vim.notify = function(_, level) warnings[#warnings + 1] = level end
  local ok, err = pcall(function()
    build({ suggestions = suggestions }, { "" })
    assert_eq(#warnings, 0)
    suggestions[32] = { seq = "ival31<Esc>ival32<Esc>" }
    local pool = build({ suggestions = suggestions }, { "" })
    assert_eq(warnings, { vim.log.levels.WARN })
    assert_eq(pool.suggestions[10].inserts[1].label, { "◆₁₀", "◇₁₀" })
    assert_eq(pool.suggestions[32].inserts[2].label, { "◆₃₂", "◇₃₂" })
  end)
  vim.notify = notify
  assert(ok, err)
end)

test("recorded folds survive unrelated mapping expansion within the insert", function()
  local build = require("vimficiency.simulate.pool").build
  local function folds(typed, keys)
    local pool = build({ suggestions = {}, user = { recording = {
      mode = "n", row = 0, col = 0, steps = { { keys = keys, typed = typed, row = 0, col = 0, mode = "n", deltas = {} } },
    } } }, { "" })
    local spans = {}
    for _, part in ipairs(pool.user.tokens[1].recorded_parts) do
      for _, span in ipairs(part.insert_parts or {}) do
        if span.fold then spans[#spans + 1] = span.text end
      end
    end
    return spans
  end
  assert_eq(folds("A(x<BS><C-w>yz<BS><BS><Esc>", "A()<C-g>U<Left>x<BS><C-w>yz<BS><BS><Esc>"),
    { "x<BS>", "yz<BS><BS>" })
  assert_eq(folds("ia<BS>.<Left>b<BS><Esc>", "ic<BS>.<Left>b<BS><Esc>"), { "b<BS>" })
  assert_eq(folds("ix<BS><Left>x<BS><Esc>", "ix<BS><Esc>"), {})
  local opening = "o<NL><BS><NL>shard'<BS>s<Esc>"
  assert_eq(folds(opening .. "<CR>Sx<BS><Esc>", opening), { "'<BS>" })
  assert_eq(folds(opening .. opening, opening), {})
  assert_eq(folds("ix<BS><Esc>", "rx"), {})
  assert_eq(folds("i<C-r>x<BS><Esc>", "i<C-r>x<BS><Esc>"), {})
end)
