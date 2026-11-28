local helpers = require("_helpers")
local explore_helpers = require("explore._helpers")
local explore = require("vimficiency.explore")

local feed = helpers.feed
local first_recommendation_in_phase = explore_helpers.first_recommendation_in_phase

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
