# Module dependencies

Choose the owner by the decision it makes. Shared representations belong in Types, Vim execution semantics in VimCore, and interpretation of arbitrary command strings in Interpreter. VimCore/Upstream holds the character primitives and operator word motions adapted to Vimficiency's byte columns and shared cursor steppers. Types.Lines imports the character primitives to keep its cursor columns on grapheme boundaries. Keeping Sequence formatting above Types avoids giving every consumer a parsing dependency.

Session scoring adapters share region selection, cursor clamping and optimizer selection through Analyze. TransformFrontier belongs to Composition because it combines strategies from more than one search. Stats stays outside the core library to keep protobuf out of its consumers. [Allowed imports](../../scripts/lint-module-deps.sh)
