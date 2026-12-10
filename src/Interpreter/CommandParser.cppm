export module vf.Interpreter.CommandParser;

import std.compat;

export {

bool isFindCommand(char key);
std::string_view readMotion(std::string_view keys, bool allowReplaySpecials);
std::string_view readTextObject(std::string_view keys);

struct ParsedOperator {
  std::size_t length;         // From the operator key to the end of its operand.
  std::size_t operandOffset;  // Relative to the operator key.
  int count;                  // Combined count, zero when neither count was explicit.
};

std::optional<ParsedOperator> parseOperator(std::string_view keys, std::size_t& i, int outerCount);

}
