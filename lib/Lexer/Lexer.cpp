//===- Lexer.cpp - ASL lexer implementation -------------------------------===//

#include "aslkit/Lexer/Lexer.h"
#include <cassert>
#include <cstring>

namespace aslkit {

static bool isLetter(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool isDigit(char c) { return c >= '0' && c <= '9'; }

static bool isHexDigit(char c) {
  return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool isIdentStart(char c) { return isLetter(c) || c == '_'; }

static bool isIdentContinue(char c) {
  return isLetter(c) || isDigit(c) || c == '_';
}

// Keywords from DDI0626 Section 5.12.2
static const char *const keywords[] = {
    "AND",          "ARBITRARY",    "IN",           "MOD",
    "NOT",          "OR",           "XOR",          "DIV",
    "DIVRM",        "accessor",     "array",        "as",
    "assert",       "begin",        "bit",          "bits",
    "boolean",      "case",         "catch",        "collection",
    "config",       "constant",     "do",           "downto",
    "else",         "elsif",        "end",          "enumeration",
    "exception",    "for",          "func",         "getter",
    "if",           "impdef",       "implementation", "integer",
    "let",          "looplimit",    "noreturn",     "of",
    "otherwise",    "pass",         "pragma",       "print",
    "println",      "pure",         "readonly",     "real",
    "record",       "recurselimit", "repeat",       "return",
    "setter",       "string",       "subtypes",     "then",
    "throw",        "to",           "try",          "type",
    "unreachable",  "until",        "var",          "when",
    "where",        "while",        "with",
};

bool isKeyword(std::string_view spelling) {
  for (const auto *kw : keywords)
    if (spelling == kw)
      return true;
  return false;
}

const char *tokenKindName(TokenKind kind) {
  switch (kind) {
  case TokenKind::IntLit:        return "int_lit";
  case TokenKind::RealLit:       return "real_lit";
  case TokenKind::BoolLit:       return "bool_lit";
  case TokenKind::BitvectorLit:  return "bitvector_lit";
  case TokenKind::MaskLit:       return "mask_lit";
  case TokenKind::StringLit:     return "string_lit";
  case TokenKind::Identifier:    return "identifier";
  case TokenKind::LParen:        return "(";
  case TokenKind::RParen:        return ")";
  case TokenKind::LBracket:      return "[";
  case TokenKind::RBracket:      return "]";
  case TokenKind::LBrace:        return "{";
  case TokenKind::RBrace:        return "}";
  case TokenKind::DoubleBracket: return "[[";
  case TokenKind::Semicolon:     return ";";
  case TokenKind::Colon:         return ":";
  case TokenKind::DoubleColon:   return "::";
  case TokenKind::Comma:         return ",";
  case TokenKind::Dot:           return ".";
  case TokenKind::DotDot:        return "..";
  case TokenKind::Plus:          return "+";
  case TokenKind::PlusColon:     return "+:";
  case TokenKind::PlusPlus:      return "++";
  case TokenKind::Minus:         return "-";
  case TokenKind::Star:          return "*";
  case TokenKind::StarColon:     return "*:";
  case TokenKind::Slash:         return "/";
  case TokenKind::Caret:         return "^";
  case TokenKind::Eq:            return "=";
  case TokenKind::EqEq:          return "==";
  case TokenKind::BangEq:        return "!=";
  case TokenKind::Lt:            return "<";
  case TokenKind::Gt:            return ">";
  case TokenKind::LtEq:          return "<=";
  case TokenKind::GtEq:          return ">=";
  case TokenKind::LtLt:          return "<<";
  case TokenKind::GtGt:          return ">>";
  case TokenKind::AmpAmp:        return "&&";
  case TokenKind::PipePipe:      return "||";
  case TokenKind::Bang:          return "!";
  case TokenKind::EqEqGt:        return "==>";
  case TokenKind::LtEqGt:        return "<=>";
  case TokenKind::EqGt:          return "=>";
  case TokenKind::Eof:           return "eof";
  case TokenKind::Error:         return "error";
  }
  return "unknown";
}

Lexer::Lexer(std::string_view source, std::string_view filename)
    : source(source), filename(filename), cur(source.data()) {}

char Lexer::current() const {
  if (atEnd())
    return '\0';
  return *cur;
}

char Lexer::advance() {
  char c = *cur++;
  if (c == '\n') {
    line++;
    column = 1;
  } else {
    column++;
  }
  return c;
}

char Lexer::peekChar() const {
  if (cur + 1 >= source.data() + source.size())
    return '\0';
  return *(cur + 1);
}

bool Lexer::atEnd() const {
  return cur >= source.data() + source.size();
}

Token Lexer::makeToken(TokenKind kind, const char *start) {
  return Token{kind, std::string_view(start, cur - start),
               SourceLocation{filename, line, column},
               static_cast<size_t>(start - source.data())};
}

Token Lexer::errorToken(const char *start) {
  return makeToken(TokenKind::Error, start);
}

void Lexer::skipWhitespaceAndComments() {
  while (!atEnd()) {
    char c = current();
    if (c == ' ' || c == '\n' || c == '\r') {
      advance();
    } else if (c == '/' && peekChar() == '/') {
      skipLineComment();
    } else if (c == '/' && peekChar() == '*') {
      if (!skipBlockComment())
        return;
    } else {
      return;
    }
  }
}

void Lexer::skipLineComment() {
  advance(); // /
  advance(); // /
  while (!atEnd() && current() != '\n')
    advance();
}

bool Lexer::skipBlockComment() {
  advance(); // /
  advance(); // *
  while (!atEnd()) {
    if (current() == '*' && peekChar() == '/') {
      advance(); // *
      advance(); // /
      return true;
    }
    advance();
  }
  return false; // unterminated
}

Token Lexer::peek() {
  if (!hasPeeked) {
    peekedToken = next();
    hasPeeked = true;
  }
  return peekedToken;
}

Token Lexer::next() {
  if (hasPeeked) {
    hasPeeked = false;
    return peekedToken;
  }

  skipWhitespaceAndComments();

  if (atEnd()) {
    return Token{TokenKind::Eof, "", SourceLocation{filename, line, column},
                 static_cast<size_t>(cur - source.data())};
  }

  const char *start = cur;
  uint32_t startLine = line;
  uint32_t startCol = column;
  char c = advance();

  auto tok = [&](TokenKind kind) -> Token {
    return Token{kind, std::string_view(start, cur - start),
                 SourceLocation{filename, startLine, startCol},
                 static_cast<size_t>(start - source.data())};
  };

  switch (c) {
  case '(':
    return tok(TokenKind::LParen);
  case ')':
    return tok(TokenKind::RParen);
  case '[':
    if (current() == '[') {
      advance();
      return tok(TokenKind::DoubleBracket);
    }
    return tok(TokenKind::LBracket);
  case ']':
    return tok(TokenKind::RBracket);
  case '{':
    return tok(TokenKind::LBrace);
  case '}':
    return tok(TokenKind::RBrace);
  case ';':
    return tok(TokenKind::Semicolon);
  case ',':
    return tok(TokenKind::Comma);
  case '^':
    return tok(TokenKind::Caret);

  case ':':
    if (current() == ':') {
      advance();
      return tok(TokenKind::DoubleColon);
    }
    return tok(TokenKind::Colon);

  case '.':
    if (current() == '.') {
      advance();
      return tok(TokenKind::DotDot);
    }
    return tok(TokenKind::Dot);

  case '+':
    if (current() == '+') {
      advance();
      return tok(TokenKind::PlusPlus);
    }
    if (current() == ':') {
      advance();
      return tok(TokenKind::PlusColon);
    }
    return tok(TokenKind::Plus);

  case '-':
    return tok(TokenKind::Minus);

  case '*':
    if (current() == ':') {
      advance();
      return tok(TokenKind::StarColon);
    }
    return tok(TokenKind::Star);

  case '/':
    return tok(TokenKind::Slash);

  case '=':
    if (current() == '=' && peekChar() == '>') {
      advance();
      advance();
      return tok(TokenKind::EqEqGt);
    }
    if (current() == '=') {
      advance();
      return tok(TokenKind::EqEq);
    }
    if (current() == '>') {
      advance();
      return tok(TokenKind::EqGt);
    }
    return tok(TokenKind::Eq);

  case '!':
    if (current() == '=') {
      advance();
      return tok(TokenKind::BangEq);
    }
    return tok(TokenKind::Bang);

  case '<':
    if (current() == '=' && peekChar() == '>') {
      advance();
      advance();
      return tok(TokenKind::LtEqGt);
    }
    if (current() == '=') {
      advance();
      return tok(TokenKind::LtEq);
    }
    if (current() == '<') {
      advance();
      return tok(TokenKind::LtLt);
    }
    return tok(TokenKind::Lt);

  case '>':
    if (current() == '=') {
      advance();
      return tok(TokenKind::GtEq);
    }
    if (current() == '>') {
      advance();
      return tok(TokenKind::GtGt);
    }
    return tok(TokenKind::Gt);

  case '&':
    if (current() == '&') {
      advance();
      return tok(TokenKind::AmpAmp);
    }
    return tok(TokenKind::Error);

  case '|':
    if (current() == '|') {
      advance();
      return tok(TokenKind::PipePipe);
    }
    return tok(TokenKind::Error);

  case '\'':
    cur = start; // back up for lexBitvectorOrMask
    return lexBitvectorOrMask();

  case '"':
    cur = start;
    return lexString();

  default:
    if (isDigit(c)) {
      cur = start;
      return lexNumber();
    }
    if (isIdentStart(c)) {
      cur = start;
      return lexIdentifierOrKeyword();
    }
    return tok(TokenKind::Error);
  }
}

Token Lexer::lexNumber() {
  const char *start = cur;
  uint32_t startLine = line;
  uint32_t startCol = column;

  bool isHex = false;
  if (current() == '0' && peekChar() == 'x') {
    advance(); // 0
    advance(); // x
    isHex = true;
    if (!isHexDigit(current()))
      return Token{TokenKind::Error, std::string_view(start, cur - start),
                   SourceLocation{filename, startLine, startCol}};
    while (isHexDigit(current()) || current() == '_')
      advance();
  } else {
    while (isDigit(current()) || current() == '_')
      advance();
  }

  // Check for real literal: int_lit "." int_lit
  if (!isHex && current() == '.' && isDigit(peekChar())) {
    advance(); // .
    while (isDigit(current()) || current() == '_')
      advance();
    return Token{TokenKind::RealLit, std::string_view(start, cur - start),
                 SourceLocation{filename, startLine, startCol}};
  }

  return Token{TokenKind::IntLit, std::string_view(start, cur - start),
               SourceLocation{filename, startLine, startCol}};
}

Token Lexer::lexIdentifierOrKeyword() {
  const char *start = cur;
  uint32_t startLine = line;
  uint32_t startCol = column;

  while (isIdentContinue(current()))
    advance();

  std::string_view spelling(start, cur - start);

  // TRUE and FALSE are boolean literals
  if (spelling == "TRUE" || spelling == "FALSE")
    return Token{TokenKind::BoolLit, spelling,
                 SourceLocation{filename, startLine, startCol}};

  return Token{TokenKind::Identifier, spelling,
               SourceLocation{filename, startLine, startCol}};
}

Token Lexer::lexBitvectorOrMask() {
  const char *start = cur;
  uint32_t startLine = line;
  uint32_t startCol = column;

  advance(); // opening '

  bool hasMaskChars = false;
  while (!atEnd() && current() != '\'') {
    char c = current();
    if (c == '0' || c == '1' || c == ' ') {
      advance();
    } else if (c == 'x' || c == '(') {
      hasMaskChars = true;
      advance();
    } else if (c == ')') {
      advance();
    } else {
      return Token{TokenKind::Error, std::string_view(start, cur - start),
                   SourceLocation{filename, startLine, startCol}};
    }
  }

  if (atEnd())
    return Token{TokenKind::Error, std::string_view(start, cur - start),
                 SourceLocation{filename, startLine, startCol}};

  advance(); // closing '

  TokenKind kind = hasMaskChars ? TokenKind::MaskLit : TokenKind::BitvectorLit;
  return Token{kind, std::string_view(start, cur - start),
               SourceLocation{filename, startLine, startCol}};
}

Token Lexer::lexString() {
  const char *start = cur;
  uint32_t startLine = line;
  uint32_t startCol = column;

  advance(); // opening "

  while (!atEnd() && current() != '"') {
    if (current() == '\\') {
      advance(); // backslash
      if (atEnd())
        break;
      char esc = current();
      if (esc != 'n' && esc != 't' && esc != '"' && esc != '\\')
        return Token{TokenKind::Error, std::string_view(start, cur - start),
                     SourceLocation{filename, startLine, startCol}};
    }
    advance();
  }

  if (atEnd())
    return Token{TokenKind::Error, std::string_view(start, cur - start),
                 SourceLocation{filename, startLine, startCol}};

  advance(); // closing "

  return Token{TokenKind::StringLit, std::string_view(start, cur - start),
               SourceLocation{filename, startLine, startCol}};
}

} // namespace aslkit
