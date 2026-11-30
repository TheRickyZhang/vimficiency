return function(ctx)
  local sim = ctx.sim
  local highlights = ctx.highlights
  local with_replay = ctx.with_replay
  local get_window = ctx.get_window
  local header_lines = ctx.header_lines
  local header_has_chunk = ctx.header_has_chunk
  local assert_eq = ctx.assert_eq
  local assert_true = ctx.assert_true

  return {
  {
    name = "View lists folds in a legend that stacks under the insert legend",
    run = function(next)
      local keys = "iab<BS>c<BS><BS><BS>xyz<Left><BS>é<BS><Esc>"
      with_replay({}, { "" }, function()
        local pane = get_window(1)
        local sequence = "Sequence i↶₁⌫◇₁←⌫é⌫<Esc>"
        assert_eq(header_lines(pane)[4], sequence)
        sim._debug_seek_to(1)
        vim.fn.maparg("C", "n", false, true).callback()
        assert_eq(vim.list_slice(header_lines(pane), 2, 6),
          { "[you] Recorded 1/1", "Mode NORMAL", sequence, "Fold legend:", "↶₁  ab⌫c⌫⌫" })
        vim.fn.maparg("I", "n", false, true).callback()
        assert_eq(vim.list_slice(header_lines(pane), 4, 8),
          { sequence, "Insert legend:", "◇₁  xyz", "Fold legend:", "↶₁  ab⌫c⌫⌫" })
        vim.fn.maparg("C", "n", false, true).callback()
        assert_true(not vim.tbl_contains(header_lines(pane), "Fold legend:"))
      end, next, { recording = { row = 0, col = 0, mode = "n", steps = { {
        keys = keys, row = 0, col = 0, mode = "n", deltas = {},
      } } } })
    end,
  },
  {
    name = "View wraps long buffer lines in both replay panes",
    run = function(next)
      local line = string.rep("x", vim.o.columns + 8)
      with_replay({ "$" }, { line }, function()
        sim._debug_seek_to(1)
        vim.cmd("redraw")
        for i = 1, 2 do
          local win = get_window(i).win
          assert_true(vim.fn.screenpos(win, 1, #line).row > vim.fn.screenpos(win, 1, 1).row)
          assert_eq(vim.api.nvim_win_get_cursor(win), { 1, #line - 1 })
          assert_true(vim.wo[win].number)
          assert_eq(vim.wo[win].relativenumber, false)
          assert_eq(vim.wo[win].showbreak, "NONE")
        end
      end, next, { recording = { row = 0, col = 0, mode = "n", steps = { {
        keys = "$", row = 0, col = #line - 1, mode = "n", deltas = {},
      } } } })
    end,
  },
  {
    name = "simulate header stays above a scrolled replay buffer",
    run = function(next)
      local lines = {}
      for i = 1, 160 do lines[i] = tostring(i) end
      with_replay({ "G", "j" }, lines, function()
        local pane = get_window(1)
        local header = assert(pane.header_win)
        local pos = vim.api.nvim_win_get_position(header)
        sim._debug_seek_to(1)
        vim.cmd("redraw")
        assert_true(vim.fn.line("w0", pane.win) > 1, "replay follows the jump")
        assert_eq(header_lines(pane)[2], "[1] Simulated 1/1")
        vim.api.nvim_win_call(pane.win, function() vim.cmd("normal! 80Gzt") end)
        assert_eq(vim.fn.line("w0", pane.win), 80)
        assert_eq(vim.api.nvim_win_get_position(header), pos)
        assert_eq(pos[1] + vim.api.nvim_win_get_height(header) + 1, vim.api.nvim_win_get_position(pane.win)[1])
        assert_true(header_has_chunk(pane, "G", highlights.REPLAY_CURRENT))
      end, next)
    end,
  },
  {
    name = "View identifies shared and exclusive inserts across recorded and simulated steps",
    run = function(next)
      with_replay({ "ARead input<Left>!<CR>界é<Left>end<Esc>" }, { "source" }, function()
        local user, suggestion = get_window(1), get_window(2)
        local recorded = header_lines(user)
        assert_eq(recorded[4], "Sequence w")
        assert_eq(recorded[5], "         i◆₁<Esc>")
        assert_eq(recorded[6], "         j")
        assert_eq(header_lines(suggestion)[4], "Sequence A ◆₁←!↵界é←◇₂ <Esc>")
        assert_true(not vim.tbl_contains(header_lines(suggestion), "Insert legend:"))
        vim.fn.maparg("I", "n", false, true).callback()
        local rows = header_lines(suggestion)
        assert_eq(rows[5], "Insert legend:")
        assert_eq(rows[6], "◆₁  Read input")
        assert_eq(rows[7], "◇₂  end")
        sim.focus(2)
        assert_eq(header_lines(get_window(1))[6], "◆₁  Read input")
        sim.escape()
        vim.fn.maparg("I", "n", false, true).callback()
        assert_true(not vim.tbl_contains(header_lines(get_window(2)), "Insert legend:"))
      end, next, { recording = { row = 0, col = 0, mode = "n", steps = { {
        keys = "wiRead<Space>input<Esc>j", row = 0, col = 9, mode = "n", deltas = {},
      } } } })
    end,
  },
  {
    name = "simulate fixed header wraps long sequences",
    run = function(next)
      with_replay({ string.rep("w", 120), "j" }, {
        "alpha beta gamma delta epsilon zeta",
      }, function()
        local seq1 = get_window(1)
        local lines = header_lines(seq1)
        assert_true(#lines > 4, "expected wrapped sequence lines")
        assert_eq(lines[1], "", "top padding row")
        assert_eq(lines[2], "[1] Simulated 0/120", "info row (label + local step)")
        assert_eq(lines[3], "Mode NORMAL", "mode row")
        assert_true(lines[4]:sub(1, 8) == "Sequence", "sequence line prefix")
        assert_true(lines[#lines]:find("─", 1, true) ~= nil, "bottom divider row")
      end, next)
    end,
  },
  {
    name = "simulate header uses shared sectionized display",
    run = function(next)
      with_replay({ "3wciwfoo<Esc>2j", "j" }, {
        "alpha beta gamma",
      }, function()
        local seq1 = get_window(1)
        local lines = header_lines(seq1)
        assert_true(lines[4]:find("Sequence 3w", 1, true) ~= nil,
          "first sequence row should show the first section")
        assert_eq(lines[5], "         ciw ◇₁ <Esc>", "edit section should align under sequence")
        assert_eq(lines[6], "         2j", "final motion section should align under sequence")
      end, next)
    end,
  },
  {
    name = "simulate header highlights current token",
    run = function(next)
      with_replay({ "3wciwfoo<Esc>2j" }, {
        "alpha beta gamma",
      }, function()
        local seq1 = get_window(1)
        sim._debug_seek_to(2)
        assert_true(header_has_chunk(seq1, "ciw", highlights.REPLAY_CURRENT),
          "current command token should be highlighted")
        assert_true(not header_has_chunk(seq1, "3w", highlights.REPLAY_CURRENT),
          "previous token should not be highlighted")

        assert_true(header_has_chunk(seq1, "◇₁", highlights.REPLAY_CURRENT),
          "current typed token should be highlighted")
      end, next)
    end,
  },
  {
    name = "simulate header does not highlight completed shorter sequence",
    run = function(next)
      with_replay({ "j", "jj" }, {
        "one",
        "two",
        "three",
      }, function()
        local seq1 = get_window(1)
        local seq2 = get_window(2)
        sim._debug_seek_to(2)
        assert_true(not header_has_chunk(seq1, "j", highlights.REPLAY_CURRENT),
          "completed shorter sequence should not keep highlighting its last token")
        assert_true(header_has_chunk(seq2, "j", highlights.REPLAY_CURRENT),
          "longer sequence should highlight the active token")
      end, next)
    end,
  },
  }
end
