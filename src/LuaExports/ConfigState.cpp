module;
#include "proto/config.pb.h"

module vf.LuaExports.Common;

import std.compat;
import vf.Keyboard.Config;
import vf.Optimizer.CountPenalty;
import vf.Optimizer.GlobalRuntimeOptions;
import vf.VimCore.VimOptions;

namespace VF::LuaExports {

Config g_config_internal = Config::uniform();

namespace {

const char* COUNT_CLASS_NAMES[] = {
#define X(name, str) str,
#include "Optimizer/XMacroCountClass.inc"
#undef X
};

struct ConfigState {
  int defaultKeyboard = UNIFORM;
  ScoreWeights weights;
  std::array<KeyInfo, KEY_COUNT> keys{};
  int shiftwidth = 8;
  bool useCountPenaltyOverrides = false;
  CountPenaltyOverrideTable countPenaltyOverrides{};
};

ConfigState g_config_state;

void syncConfig() {
  switch (g_config_state.defaultKeyboard) {
  case QWERTY:
    g_config_internal = Config::qwerty();
    break;
  case COLEMAK_DH:
    g_config_internal = Config::colemakDh();
    break;
  case UNIFORM:
  case NONE:
    g_config_internal = Config::uniform();
    break;
  }

  g_config_internal.weights = g_config_state.weights;

  for (size_t i = 0; i < KEY_COUNT; i++) {
    const KeyInfo& src = g_config_state.keys[i];
    if (src.hand != Hand::None) g_config_internal.keyInfo[i] = src;
  }

  VimOptions::shiftwidthRef() = g_config_state.shiftwidth;

  auto& runtimeOptions = globalRuntimeOptions();
  runtimeOptions.useCountPenaltyOverrides = g_config_state.useCountPenaltyOverrides;
  runtimeOptions.countPenaltyOverrides = g_config_state.countPenaltyOverrides;
}

Expected<int> countClassIndex(const vf::config::CountPenaltyOverride& override) {
  if (override.has_class_name()) {
    const auto it = std::find(
        std::begin(COUNT_CLASS_NAMES), std::end(COUNT_CLASS_NAMES),
        std::string_view(override.class_name()));
    if (it == std::end(COUNT_CLASS_NAMES)) {
      return unexpectedError("Unknown count penalty class: " + override.class_name());
    }
    return it - std::begin(COUNT_CLASS_NAMES);
  }
  const int index = override.class_index();
  if (index < 0 || index >= static_cast<int>(CountClassCOUNT)) {
    return unexpectedError("Count penalty class out of range: " + std::to_string(index));
  }
  return index;
}

}  // namespace

std::span<const char* const> countClassNames() { return COUNT_CLASS_NAMES; }

Expected<void> applyConfig(std::string_view serialized, void (*beforeInstall)()) {
  const auto parsed = parseRequest<vf::config::Config>(serialized.data(), serialized.size());
  if (!parsed) return std::unexpected(parsed.error());
  const vf::config::Config& msg = *parsed;

  ConfigState next;

  if (msg.has_default_keyboard()) next.defaultKeyboard = msg.default_keyboard();
  if (msg.has_shiftwidth()) next.shiftwidth = msg.shiftwidth();
  if (next.defaultKeyboard < NONE || next.defaultKeyboard > COLEMAK_DH)
    return unexpectedError("default_keyboard is outside the supported layouts");
  if (next.shiftwidth < 0) return unexpectedError("shiftwidth must be non-negative");

  const vf::config::Weights& w = msg.weights();
  if (!std::isfinite(w.key_weight()) || !std::isfinite(w.same_finger_weight()) ||
      !std::isfinite(w.same_key_weight()) || !std::isfinite(w.alt_hand_weight()) ||
      !std::isfinite(w.good_roll_weight()) || !std::isfinite(w.bad_roll_weight()))
    return unexpectedError("weights must be finite");
  if (w.has_key_weight())         next.weights.key_weight = w.key_weight();
  if (w.has_same_finger_weight()) next.weights.same_finger_weight = w.same_finger_weight();
  if (w.has_same_key_weight())    next.weights.same_key_weight = w.same_key_weight();
  if (w.has_alt_hand_weight())    next.weights.alt_hand_weight = w.alt_hand_weight();
  if (w.has_good_roll_weight())   next.weights.good_roll_weight = w.good_roll_weight();
  if (w.has_bad_roll_weight())    next.weights.bad_roll_weight = w.bad_roll_weight();

  for (const vf::config::KeyInfo& key : msg.keys()) {
    if (key.key() < 0 || key.key() >= static_cast<int>(KEY_COUNT)) {
      return unexpectedError("Key index out of range: " + std::to_string(key.key()));
    }
    if (key.hand() < 0 || key.hand() >= HAND_COUNT ||
        key.finger() < 0 || key.finger() >= FINGER_COUNT)
      return unexpectedError("Key hand or finger index out of range");
    if (!std::isfinite(key.base_cost())) return unexpectedError("Key base_cost must be finite");
    next.keys[key.key()] = KeyInfo{
        .hand = static_cast<Hand>(key.hand()),
        .finger = static_cast<Finger>(key.finger()),
        .base_cost = key.base_cost(),
    };
  }

  if (msg.count_penalty_overrides_size() > 0) {
    next.useCountPenaltyOverrides = true;
    next.countPenaltyOverrides = {};
    for (const vf::config::CountPenaltyOverride& override : msg.count_penalty_overrides()) {
      if (!std::isfinite(override.base()) || !std::isfinite(override.count_slope()) ||
          !std::isfinite(override.span_slope()))
        return unexpectedError("Count penalty values must be finite");
      auto index = countClassIndex(override);
      if (!index) return std::unexpected(index.error());
      PartialCountPenaltyParams params;
      if (override.has_base()) params.base = override.base();
      if (override.has_count_slope()) params.countSlope = override.count_slope();
      if (override.has_span_slope()) params.spanSlope = override.span_slope();
      if (params.base || params.countSlope || params.spanSlope) {
        next.countPenaltyOverrides[*index] = params;
      }
    }
  }
  if (msg.has_use_count_penalty_overrides()) {
    next.useCountPenaltyOverrides = msg.use_count_penalty_overrides();
  }

  if (beforeInstall) beforeInstall();
  g_config_state = next;
  syncConfig();
  return {};
}

void resetConfig() {
  g_config_state = {};
  syncConfig();
}

std::string describeConfig() {
  std::ostringstream oss;

  oss << "=== Config Debug ===\n";
  oss << "default_keyboard: " << g_config_state.defaultKeyboard << "\n";
  oss << "shiftwidth: " << VimOptions::shiftwidth() << "\n";
  oss << "\n--- Weights (configured) ---\n";
  oss << "key_weight: " << g_config_state.weights.key_weight << "\n";
  oss << "same_finger_weight: " << g_config_state.weights.same_finger_weight << "\n";
  oss << "same_key_weight: " << g_config_state.weights.same_key_weight << "\n";
  oss << "alt_hand_weight: " << g_config_state.weights.alt_hand_weight << "\n";

  oss << "\n--- Weights (Internal) ---\n";
  oss << "key_weight: " << g_config_internal.weights.key_weight << "\n";
  oss << "same_finger_weight: " << g_config_internal.weights.same_finger_weight << "\n";
  oss << "\n--- Count Penalty Overrides ---\n";
  oss << "use_count_penalty_overrides: " << g_config_state.useCountPenaltyOverrides << "\n";

  oss << "\n--- Sample Keys (Internal) ---\n";
  auto show_key = [&](Key k, const char *name) {
    auto &info = g_config_internal.keyInfo[static_cast<size_t>(k)];
    oss << name << ": hand=" << static_cast<int>(info.hand)
        << " finger=" << static_cast<int>(info.finger)
        << " cost=" << info.base_cost << "\n";
  };
  show_key(Key::Key_Space, "Space");
  show_key(Key::Key_J, "J");
  show_key(Key::Key_K, "K");

  return oss.str();
}

}  // namespace VF::LuaExports
