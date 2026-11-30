#include "LuaExports/Api.h"
#include "Optimizer/OptimizerParamFields.h"
#include "Utils/CheckMacro.h"
#include "proto/common.pb.h"
#include "proto/search.pb.h"
#include "proto/session.pb.h"

import std.compat;
import vf.LuaExports.Common;
import vf.LuaExports.Logic;
import vf.LuaExports.Payload;
import vf.Interpreter.MovementInterpreter;
import vf.Interpreter.SequenceParser;
import vf.Optimizer.CompositionOptimizer.CompositionOptimizerParams;
import vf.Optimizer.NavOptimizer.NavOptimizerParams;
import vf.Optimizer.OptimizerParamOverrides;
import vf.Optimizer.OptimizerParamsBase;
import vf.Optimizer.TransformOptimizer.TransformOptimizerParams;
import vf.Types.KeyNotation;
import vf.Types.Lines;
import vf.Utils.Debug;

using namespace std;
using namespace VF::LuaExports;

namespace {

using vf::session::Token;

// Sending the kind is the point of the tokenize_* exports: without it, the
// Lua side would keep parallel classifier tables to re-derive what the
// parser already knows, and they'd drift. See `dev/lua/replay-precompute.md`.
Token::Kind tokenKind(TokenKind kind) {
  switch (kind) {
    case TokenKind::Movement:  return Token::movement;
    case TokenKind::Delete:    return Token::delete_;
    case TokenKind::Change:    return Token::change;
    case TokenKind::Visual:    return Token::visual;
    case TokenKind::TypedText: return Token::typed;
    case TokenKind::Escape:    return Token::escape;
  }
  CHECK(false, "unhandled TokenKind");
}

vector<bool> correctionKeys(const vector<string_view>& keys) {
  vector<bool> matched(keys.size());
  vector<size_t> pending;
  for (size_t i = 0; i < keys.size(); ++i) {
    const auto key = keys[i];
    const auto ch = parseDisplayChar(key);
    if (ch && *ch >= ' ' && *ch <= '~') {
      pending.push_back(i);
    } else if (key == "<BS>") {
      if (!pending.empty()) {
        matched[pending.back()] = matched[i] = true;
        pending.pop_back();
      }
    } else {
      pending.clear();
      if (key == "<C-g>" && i + 1 < keys.size() && keys[i + 1] == "U") {
        ++i;
        continue;
      }
      if (key == "<C-w>" || key == "<C-u>" || key == "<C-h>") continue;
      // Commands such as Ctrl-R can consume the next printable key as an argument.
      if (isKeyName(key) && !ch && key != "<Left>" && key != "<Right>" &&
          key != "<Up>" && key != "<Down>" && key != "<End>" && key != "<Home>") break;
      if (ch && *ch < ' ' && *ch != '\t' && *ch != '\n' && *ch != '\r') break;
    }
  }
  return matched;
}

void addToken(vf::session::Tokens& msg, TokenKind kind, string_view text, bool foldCorrections) {
  Token* token = msg.add_tokens();
  token->set_text(text);
  token->set_kind(tokenKind(kind));
  if (kind != TokenKind::TypedText) return;

  Token::InsertPart* part = nullptr;
  const auto keys = splitKeys(text);
  const auto matched = foldCorrections && text.contains("<BS>") ? correctionKeys(keys) : vector<bool>{};
  for (size_t i = 0; i < keys.size(); ++i) {
    const auto key = keys[i];
    const bool correction = !matched.empty() && matched[i];
    const auto ch = parseDisplayChar(key);
    const bool literal = !correction && isCharacterKey(key) && (!ch || static_cast<unsigned char>(*ch) >= ' ') && ch != '\x7f';
    if (!part || part->literal() != literal || part->correction() != correction) {
      part = token->add_insert_parts();
      part->set_literal(literal);
      part->set_correction(correction);
    }
    if (literal && ch) part->mutable_text()->push_back(*ch);
    else part->mutable_text()->append(key);
  }
}

bool sameCommand(const TaggedToken& a, const TaggedToken& b) {
  return a.kind == b.kind && (a.kind == TokenKind::TypedText || a.token == b.token);
}

void retainMatchingCorrections(Token& typed, const Token& resolved) {
  const auto& a = typed.insert_parts();
  const auto& b = resolved.insert_parts();
  const auto samePart = [](const Token::InsertPart& x, const Token::InsertPart& y) {
    return x.literal() == y.literal() && x.correction() == y.correction() && x.text() == y.text();
  };
  const auto prefix = ranges::mismatch(a, b, samePart).in1 - a.begin();
  if (prefix == a.size() && prefix == b.size()) return;
  const auto suffix = ranges::mismatch(a | views::reverse, b | views::reverse, samePart).in1 - a.rbegin();
  // A repeated span in the longer stream can match the same span at both ends.
  const auto overlap = max<ptrdiff_t>(0, prefix + suffix - min(a.size(), b.size()));
  for (int i = prefix - overlap; i < a.size() - suffix + overlap; ++i) {
    typed.mutable_insert_parts(i)->set_correction(false);
  }
}

vf::session::Tokens observedFolds(const vf::session::SequenceRequest& req, const vf::session::Tokens& tokens) {
  vf::session::Tokens out;
  const string_view text = req.seq();
  size_t pos = 0;
  size_t tokenBegin = 0;
  int i = 0;
  auto appendUntil = [&](size_t end, bool folded) {
    if (folded) {
      auto* token = out.add_tokens();
      token->set_kind(Token::typed);
      token->set_text(text.substr(pos, end - pos));
      auto* part = token->add_insert_parts();
      part->set_text(token->text());
      part->set_correction(true);
    }
    while (pos < end) {
      const auto& token = tokens.tokens(i);
      const size_t tokenEnd = tokenBegin + token.text().size();
      const size_t next = min(end, tokenEnd);
      if (!folded) {
        if (pos == tokenBegin && next == tokenEnd) {
          *out.add_tokens() = token;
        } else if (token.kind() == Token::typed) {
          addToken(out, TokenKind::TypedText, text.substr(pos, next - pos), false);
        } else {
          auto* piece = out.add_tokens();
          piece->set_kind(token.kind());
          piece->set_text(text.substr(pos, next - pos));
        }
      }
      pos = next;
      if (pos == tokenEnd) {
        tokenBegin = pos;
        ++i;
      }
    }
  };
  for (int n = 0; n < req.fold_offsets_size(); n += 2) {
    appendUntil(req.fold_offsets(n), false);
    appendUntil(req.fold_offsets(n + 1), true);
  }
  appendUntil(text.size(), false);
  return out;
}

void setDefault(vf::search::ParamDefault* out, bool v) { out->set_bool_value(v); }
void setDefault(vf::search::ParamDefault* out, int v) { out->set_int_value(v); }
void setDefault(vf::search::ParamDefault* out, double v) { out->set_number_value(v); }

}  // namespace

extern "C" {

VFByteSlice vf_validate_optimizer_overrides(const char* request, size_t request_len) {
  static string storage;
  return guardedRequest<vf::Text>(storage, request, request_len, [](const vf::Text& text) -> ProtoResult {
    auto overrides = logic::parseOverrides(text.text());
    if (!overrides) return unexpected(overrides.error());
    return proto(vf::Empty{});
  });
}

VFByteSlice vf_tokenize_movements(const char* request, size_t request_len) {
  static string storage;
  return guardedRequest<vf::session::SequenceRequest>(
      storage, request, request_len, [](const vf::session::SequenceRequest& req) -> ProtoResult {
        auto motions = parseMovements(req.seq());
        if (!motions) return unexpectedError(formatMovementParseError(motions.error()));

        // All motion-parser output is TokenKind::Movement by construction.
        vf::session::Tokens msg;
        for (const auto& motion : *motions) {
          ostringstream oss;
          oss << motion;
          addToken(msg, TokenKind::Movement, oss.str(), false);
        }
        return proto(msg);
      });
}

VFByteSlice vf_tokenize_sequence(const char* request, size_t request_len) {
  static string storage;
  return guardedRequest<vf::session::SequenceRequest>(
      storage, request, request_len, [](const vf::session::SequenceRequest& req) -> ProtoResult {
        auto tokens = parseSequence(req.seq());
        if (req.fold_offsets_size() % 2 != 0) return unexpectedError("incomplete fold offsets");
        size_t last = 0;
        for (int i = 0; i < req.fold_offsets_size(); i += 2) {
          const auto begin = req.fold_offsets(i), end = req.fold_offsets(i + 1);
          if (begin < last || begin >= end || end > req.seq().size()) return unexpectedError("invalid fold offsets");
          last = end;
        }
        if (last) {
          string_view rest = req.seq();
          if (tokens) {
            for (const auto& token : *tokens) {
              if (!rest.starts_with(token.token)) break;
              rest.remove_prefix(token.token.size());
            }
          }
          if (!rest.empty()) tokens = vector<TaggedToken>{{req.seq(), TokenKind::Movement}};
        }
        if (!tokens) return unexpectedError(formatSequenceParseError(tokens.error(), req.seq()));

        vf::session::Tokens msg;
        size_t foldEnd = req.fold_corrections() ? tokens->size() : 0;
        optional<vector<TaggedToken>> resolved;
        if (foldEnd && req.has_resolved_seq() && req.seq() != req.resolved_seq()) {
          auto parsed = parseSequence(req.resolved_seq());
          foldEnd = 0;
          if (parsed && parsed->size() <= tokens->size()) {
            // Deferred input can append presses for a later command to this delivery.
            const bool complete = parsed->size() == tokens->size();
            const auto& keys = req.resolved_seq();
            const bool uniquePrefix = !parsed->empty() && !keys.empty() && req.seq().starts_with(keys) &&
                                      req.seq().find(keys, 1) == string::npos &&
                                      parsed->back().kind == TokenKind::Escape;
            if ((complete || uniquePrefix) &&
                ranges::equal(*tokens | views::take(parsed->size()), *parsed, sameCommand)) {
              foldEnd = parsed->size();
              resolved = std::move(*parsed);
            }
          }
        }

        for (size_t i = 0; i < tokens->size(); ++i) {
          const auto& tok = (*tokens)[i];
          addToken(msg, tok.kind, tok.token, i < foldEnd);
          if (resolved && i < foldEnd && tok.kind == TokenKind::TypedText && tok.token != (*resolved)[i].token) {
            vf::session::Tokens comparison;
            addToken(comparison, tok.kind, (*resolved)[i].token, true);
            retainMatchingCorrections(*msg.mutable_tokens(msg.tokens_size() - 1), comparison.tokens(0));
          }
        }
        if (last) return proto(observedFolds(req, msg));
        return proto(msg);
      });
}

VFByteSlice vf_build_sequence(const char* request, size_t request_len) {
  static string storage;
  return guardedRequest<vf::session::BuildSequenceRequest>(
      storage, request, request_len, [](const vf::session::BuildSequenceRequest& req) {
        vector<logic::KeyEvent> events;
        events.reserve(req.events_size());
        for (const auto& ev : req.events()) {
          events.push_back({.mode = ev.mode(), .keyTyped = ev.key_typed()});
        }
        vf::Text msg;
        msg.set_text(logic::buildKeySequence(events));
        return proto(msg);
      });
}

VFByteSlice vf_typed_keys(const char* request, size_t request_len) {
  static string storage;
  return guardedRequest<vf::session::TypedKeysRequest>(
      storage, request, request_len, [](const vf::session::TypedKeysRequest& req) {
        vector<logic::KeyInput> inputs;
        inputs.reserve(req.inputs_size());
        for (const auto& input : req.inputs()) {
          inputs.push_back({.keys = input.keys(), .fed = input.fed(), .insert = input.insert()});
        }
        const logic::TypedKeys keys = logic::typedKeys(inputs);
        vf::session::TypedKeys msg;
        msg.set_typed(keys.typed);
        msg.set_typed_insert(keys.typedInsert);
        return proto(msg);
      });
}

VFByteSlice vf_manual_evict_reason(const char* request, size_t request_len) {
  static string storage;
  return guardedRequest<vf::session::ManualEvictRequest>(
      storage, request, request_len, [](const vf::session::ManualEvictRequest& req) -> ProtoResult {
        if (req.start_row() < 0 || req.cursor_row() < 0)
          return unexpectedError("start_row and cursor_row must be non-negative");
        if (req.now_ns() < 0 || req.last_key_time_ns() < 0)
          return unexpectedError("monotonic timestamps must be non-negative");
        if (req.max_search_lines() < 0)
          return unexpectedError("max_search_lines must be non-negative");
        if (req.manual_idle_timeout_seconds() < 0)
          return unexpectedError("manual_idle_timeout_seconds must be non-negative");
        vf::session::ManualEvict msg;
        msg.set_reason(static_cast<vf::session::ManualEvict::Reason>(logic::manualEvictReason(
            req.start_row(),
            req.cursor_row(),
            req.last_key_time_ns(),
            req.has_last_key_time_ns(),
            req.now_ns(),
            req.max_search_lines(),
            req.manual_idle_timeout_seconds())));
        return proto(msg);
      });
}

// Lua settings_schema consumes these defaults without mirroring C++ values.
VFByteSlice vf_get_optimizer_defaults() {
  static string storage;
  return guarded(storage, [] {
    vf::search::OptimizerDefaults msg;
#define VF_EMIT_FIELD(type, name, withName, def) \
    { auto* d = scope->Add(); d->set_name(#name); setDefault(d, p.name); }
#define VF_EMIT_SCOPE(field, Params, FIELDS) \
    { const Params p; auto* scope = msg.mutable_##field(); FIELDS(VF_EMIT_FIELD) }
    VF_EMIT_SCOPE(shared, OptimizerParamsBase, OPTIMIZER_BASE_FIELDS)
    VF_EMIT_SCOPE(nav, NavOptimizerParams, NAV_ALL_FIELDS)
    VF_EMIT_SCOPE(transform, TransformOptimizerParams, TRANSFORM_ALL_FIELDS)
    VF_EMIT_SCOPE(composition, CompositionOptimizerParams, COMPOSITION_ALL_FIELDS)
#undef VF_EMIT_SCOPE
#undef VF_EMIT_FIELD
    return proto(msg);
  });
}

}
