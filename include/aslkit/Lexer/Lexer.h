//===- Lexer.h - ASL lexer ----------------------------------------*- C++ -*-===//

#ifndef ASLKIT_LEXER_LEXER_H
#define ASLKIT_LEXER_LEXER_H

#include "aslkit/Lexer/Token.h"
#include <string_view>

namespace aslkit {

class Lexer {
public:
  Lexer(std::string_view source, std::string_view filename = "<input>");

  Token next();
  Token peek();

private:
  char current() const;
  char advance();
  char peekChar() const;
  bool atEnd() const;
  void skipWhitespaceAndComments();
  void skipLineComment();
  bool skipBlockComment();

  Token makeToken(TokenKind kind, const char *start);
  Token errorToken(const char *start);

  Token lexNumber();
  Token lexIdentifierOrKeyword();
  Token lexBitvectorOrMask();
  Token lexString();

  std::string_view source;
  std::string_view filename;
  const char *cur;
  uint32_t line = 1;
  uint32_t column = 1;

  bool hasPeeked = false;
  Token peekedToken;
};

} // namespace aslkit

#endif // ASLKIT_LEXER_LEXER_H
