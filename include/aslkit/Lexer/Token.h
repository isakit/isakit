//===- Token.h - ASL token definitions --------------------------*- C++ -*-===//

#ifndef ASLKIT_LEXER_TOKEN_H
#define ASLKIT_LEXER_TOKEN_H

#include "aslkit/Support/SourceLocation.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace aslkit {

enum class TokenKind : uint8_t {
  // Literals
  IntLit,
  RealLit,
  BoolLit,
  BitvectorLit,
  MaskLit,
  StringLit,

  // Identifier (keywords are identifiers with reserved spelling)
  Identifier,

  // Punctuation
  LParen,        // (
  RParen,        // )
  LBracket,      // [
  RBracket,      // ]
  LBrace,        // {
  RBrace,        // }
  DoubleBracket, // [[
  Semicolon,     // ;
  Colon,         // :
  DoubleColon,   // ::
  Comma,         // ,
  Dot,           // .
  DotDot,        // ..

  // Operators
  Plus,          // +
  PlusColon,     // +:
  PlusPlus,      // ++
  Minus,         // -
  Star,          // *
  StarColon,     // *:
  Slash,         // /
  Caret,         // ^
  Eq,            // =
  EqEq,          // ==
  BangEq,        // !=
  Lt,            // <
  Gt,            // >
  LtEq,          // <=
  GtEq,          // >=
  LtLt,          // <<
  GtGt,          // >>
  AmpAmp,        // &&
  PipePipe,      // ||
  Bang,          // !
  EqEqGt,        // ==>
  LtEqGt,        // <=>
  EqGt,          // =>

  // Special
  Eof,
  Error,
};

struct Token {
  TokenKind kind;
  std::string_view spelling;
  SourceLocation loc;
  size_t offset = 0; // byte offset into source buffer

  bool is(TokenKind k) const { return kind == k; }
  bool isNot(TokenKind k) const { return kind != k; }
  bool isKeyword(std::string_view kw) const {
    return kind == TokenKind::Identifier && spelling == kw;
  }
};

const char *tokenKindName(TokenKind kind);
bool isKeyword(std::string_view spelling);

} // namespace aslkit

#endif // ASLKIT_LEXER_TOKEN_H
