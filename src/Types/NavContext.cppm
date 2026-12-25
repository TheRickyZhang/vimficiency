export module vf.Types.NavContext;

import std.compat;

export {

struct ScreenLayout {
  bool wrap = false;
  int firstWidth = 0;
  int continuationWidth = 0;
  // 0 when a tab's cells do not follow fixed stops: 'vartabstop', or 'list' without a tab listchar.
  int tabstop = 0;
  // 'list' rests the cursor on a tab's first cell instead of its last.
  bool list = false;
  // 'linebreak', 'breakindent' or 'showbreak' moves where the rows of a wrapped line begin.
  bool unevenRows = false;

  constexpr bool known() const { return firstWidth > 0 && continuationWidth > 0; }
  constexpr bool operator==(const ScreenLayout&) const = default;
};

struct NavContext {
  int windowHeight;
  int scrollAmount;
  ScreenLayout screen;

  inline NavContext(int window_height, int scroll_amount) :
    windowHeight(window_height), scrollAmount(scroll_amount) {}

  // Observed from window, scroll on my neovim instance (normally 40 for full screen, minus gaps for hyprland)
  inline NavContext() : windowHeight(39), scrollAmount(19) {}
};

}  // export
