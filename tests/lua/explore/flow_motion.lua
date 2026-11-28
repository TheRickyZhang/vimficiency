local helpers = require("_helpers")
local explore_helpers = require("explore._helpers")
local explore = require("vimficiency.explore")

local feed = helpers.feed
local first_recommendation_in_phase = explore_helpers.first_recommendation_in_phase

test("Explore help and its close key stay out of the next scratch motion", function()
  explore_helpers.open_scenario_flow("help-motion", "motion_word", function(buf)
    helpers.feed_with_remap("?")
    assert_true(vim.api.nvim_get_current_buf() ~= buf, "help should have focus")
    helpers.feed_with_remap("q")
    assert_eq(vim.api.nvim_get_current_buf(), buf)
    feed("l")
    explore_helpers.trigger_cursor_moved(buf)
    explore_helpers.wait_for("one scratch motion should be committed", function()
      return explore.status().cursor.col == 1
    end)
    local after_help = explore.status()
    assert_eq(after_help.seq, "l")
    helpers.feed_with_remap("u")
    assert_eq(explore.status().seq, "")
    assert_eq(explore.status().cursor.col, 0)
    feed("l")
    explore_helpers.trigger_cursor_moved(buf)
    explore_helpers.wait_for("repeated motion should have the same effort", function()
      local current = explore.status()
      return current.seq == "l" and current.cost == after_help.cost
    end)
  end)
end)

test("Explore window switches stay out of the next scratch edit and its undo", function()
  explore_helpers.open_scenario_flow("window-edit", "replace_char", function(buf)
    local view = explore_helpers.current_view()
    feed("<C-w>h")
    assert_eq(vim.api.nvim_get_current_buf(), view.list_buf)
    feed("<C-w>l")
    assert_eq(vim.api.nvim_get_current_win(), view.scratch.win)
    feed("rB")
    vim.api.nvim_exec_autocmds("TextChanged", { buffer = buf })
    explore_helpers.wait_for("replacement should complete", function()
      return explore.status().is_completed
    end)
    assert_eq(explore.status().seq, "rB")
    helpers.feed_with_remap("u")
    local undone = explore.status()
    assert_eq(undone.seq, "")
    assert_eq(undone.cost, 0)
    assert_eq(undone.scratch_lines, { "abc" })
    assert_eq(undone.cursor.col, 1)
  end)
end)

test("Explore records both scratch commands when the snapshot is deferred", function()
  explore_helpers.open_scenario_flow("deferred-commands", "delete_mid_word", function(buf)
    feed("w<C-w>h<C-w>lx")
    vim.api.nvim_exec_autocmds("TextChanged", { buffer = buf })
    explore_helpers.wait_for("both commands should reach the scratch goal", function()
      return explore.status().is_completed
    end)
    local done = explore.status()
    assert_eq(done.seq, "wx")
    assert_eq(done.scratch_lines, { "ab de" })
    assert_eq(done.session_lines, done.scratch_lines)
    assert_eq(done.cursor.col, 3)
  end)
end)

test("Explore labels use the scratch window's display cells", function()
  explore_helpers.open_scenario_flow("tab-tags", "motion_word", function(buf)
    local view = explore_helpers.current_view()
    vim.api.nvim_buf_set_lines(buf, 0, -1, false, { "\t界x" })
    vim.bo[buf].tabstop = 4
    view.display_mode = "above"
    local motion = first_recommendation_in_phase("Navigate")
    motion.landing = { row = 0, col = 4 }
    motion.text = "w"
    view.recommendations = { motion }
    require("vimficiency.explore.render.tags").render(view)
    local ns = vim.api.nvim_create_namespace("vimfy_explore_tags")
    local marks = vim.api.nvim_buf_get_extmarks(buf, ns, 0, -1, { details = true })
    for _, mark in ipairs(marks) do
      local lines = mark[4].virt_lines
      if lines then
        assert_eq(lines[1][1][1], string.rep(" ", 6))
        assert_eq(lines[1][2][1], "w")
        return
      end
    end
    error("missing Explore label")
  end)
end)

test("explore flow: natural motion updates cursor and completes motion-only goal", function()
  helpers.silence_notify(function()
    explore_helpers.open_scenario_flow("flow-motion", "motion_word", function(scratch_buf)
      local motion = first_recommendation_in_phase("Navigate")
      feed(motion.text)
      explore_helpers.trigger_cursor_moved(scratch_buf)

      explore_helpers.wait_for("motion-only goal should complete", function()
        local st = explore.status()
        return st
          and st.is_completed
          and st.cursor.row == motion.landing.row
          and st.cursor.col == motion.landing.col
          and st.seq ~= ""
      end)
      assert_eq(explore.status().scratch_lines, { "foo bar" })
    end)
  end)
end)

test("explore flow: f space follows live cursor state", function()
  helpers.silence_notify(function()
    explore_helpers.open_scenario_flow("flow-f-space", "find_space", function(scratch_buf)
      feed("f<Space>")
      explore_helpers.trigger_cursor_moved(scratch_buf)

      explore_helpers.wait_for("f<Space> should update the explored cursor", function()
        local st = explore.status()
        return st
          and st.is_completed
          and st.cursor.col == 3
          and st.scratch_cursor.col == 3
          and st.seq == "f<Space>"
      end)
    end)
  end)
end)

test("explore flow: live cursor move leaves transform range despite buffered keys", function()
  helpers.silence_notify(function()
    explore_helpers.open_scenario_flow("flow-ciw-precursor", "replace_char", function()
      local view = explore_helpers.current_view()
      local handlers = require("vimficiency.explore.input.handlers")
      view.on_key_buffer = "ci"
      explore_helpers.set_scratch({ "abc" }, { 1, 0 })

      handlers.on_cursor_moved()

      local st = explore.status()
      assert_eq(st.phase.kind, "Navigate")
      assert_eq(view.on_key_buffer, "")
      assert_eq(st.scratch_cursor.col, 0)
    end)
  end)
end)
