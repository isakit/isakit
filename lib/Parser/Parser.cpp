//===- Parser.cpp - ASL parser implementation -----------------------------===//

#include "aslkit/Parser/Parser.h"
#include <cassert>
#include <cstdio>

namespace aslkit {

Parser::Parser(Lexer &lexer) : lexer(lexer) { tok = lexer.next(); }

//===----------------------------------------------------------------------===//
// Token management
//===----------------------------------------------------------------------===//

Token Parser::consumeToken() {
  Token prev = tok;
  tok = lexer.next();
  return prev;
}

bool Parser::consumeIf(TokenKind kind) {
  if (tok.is(kind)) {
    consumeToken();
    return true;
  }
  return false;
}

bool Parser::consumeIfKeyword(std::string_view kw) {
  if (tok.isKeyword(kw)) {
    consumeToken();
    return true;
  }
  return false;
}

ParseResult Parser::parseToken(TokenKind kind, const char *msg) {
  if (consumeIf(kind))
    return false;
  return emitError(msg);
}

ParseResult Parser::parseKeyword(std::string_view kw, const char *msg) {
  if (consumeIfKeyword(kw))
    return false;
  return emitError(msg);
}

ParseResult Parser::parseIdentifier(std::string &result) {
  if (tok.isNot(TokenKind::Identifier))
    return emitError("expected identifier");
  result = std::string(tok.spelling);
  consumeToken();
  return false;
}

ParseResult Parser::parseSemicolon() {
  return parseToken(TokenKind::Semicolon, "expected ';'");
}

//===----------------------------------------------------------------------===//
// Error reporting
//===----------------------------------------------------------------------===//

ParseResult Parser::emitError(const char *msg) {
  return emitError(tok.loc, msg);
}

ParseResult Parser::emitError(SourceLocation loc, const char *msg) {
  if (loc.isValid())
    std::fprintf(stderr, "%.*s:%u:%u: error: %s (got '%.*s')\n",
                 static_cast<int>(loc.filename.size()), loc.filename.data(),
                 loc.line, loc.column, msg,
                 static_cast<int>(tok.spelling.size()), tok.spelling.data());
  else
    std::fprintf(stderr, "error: %s\n", msg);
  return true;
}

//===----------------------------------------------------------------------===//
// Specification
//===----------------------------------------------------------------------===//

ParseResult Parser::parseSpecification(Specification &spec) {
  while (tok.isNot(TokenKind::Eof)) {
    size_t startOff = tok.offset;
    DeclPtr decl;
    if (parseDecl(decl))
      return true;
    decl->srcStart = startOff;
    decl->srcEnd = tok.offset;
    spec.decls.push_back(std::move(decl));
  }
  return false;
}


//===----------------------------------------------------------------------===//
// Declarations
//===----------------------------------------------------------------------===//

ParseResult Parser::parseDecl(DeclPtr &result) {
  SourceLocation loc = tok.loc;

  // Parse optional qualifiers
  Qualifier qual = Qualifier::None;
  bool isImpdef = false;

  if (consumeIfKeyword("pure"))
    qual = Qualifier::Pure;
  else if (consumeIfKeyword("readonly"))
    qual = Qualifier::Readonly;
  else if (consumeIfKeyword("noreturn"))
    qual = Qualifier::Noreturn;

  if (consumeIfKeyword("impdef") || consumeIfKeyword("implementation"))
    isImpdef = true;

  if (tok.isKeyword("func"))
    return parseFuncDecl(result, qual, isImpdef);

  if (tok.isKeyword("accessor"))
    return parseAccessorDecl(result, isImpdef);

  if (tok.isKeyword("type"))
    return parseTypeDecl(result);

  if (tok.isKeyword("let") || tok.isKeyword("constant") ||
      tok.isKeyword("var") || tok.isKeyword("config"))
    return parseGlobalDecl(result);

  if (tok.isKeyword("pragma")) {
    consumeToken();
    result = std::make_unique<Decl>(DeclKind::Pragma, loc);
    if (parseIdentifier(result->name))
      return true;
    // Skip pragma arguments
    while (!tok.is(TokenKind::Semicolon) && !tok.is(TokenKind::Eof))
      consumeToken();
    return parseSemicolon();
  }

  return emitError("expected declaration");
}

ParseResult Parser::parseFuncDecl(DeclPtr &result, Qualifier qual,
                                  bool isImpdef) {
  SourceLocation loc = tok.loc;
  consumeToken(); // 'func'

  result = std::make_unique<Decl>(DeclKind::Func, loc);
  result->qualifier = qual;
  result->isImpdef = isImpdef;

  if (parseIdentifier(result->name))
    return true;

  if (parseParamsOpt(result->typeParams))
    return true;

  if (parseFuncArgs(result->funcArgs))
    return true;

  // Optional return type
  if (consumeIf(TokenKind::EqGt)) {
    result->returnType = std::make_unique<Type>(TypeKind::Integer, tok.loc);
    if (parseType(result->returnType))
      return true;
  }

  // Optional recurselimit
  if (consumeIfKeyword("recurselimit")) {
    if (parseExpr(result->recurseLimit))
      return true;
  }

  // Function body
  return parseFuncBody(result->body);
}

ParseResult Parser::parseAccessorDecl(DeclPtr &result, bool isImpdef) {
  SourceLocation loc = tok.loc;
  consumeToken(); // 'accessor'

  result = std::make_unique<Decl>(DeclKind::Accessor, loc);
  result->isImpdef = isImpdef;

  if (parseIdentifier(result->name))
    return true;

  if (parseParamsOpt(result->typeParams))
    return true;

  if (parseFuncArgs(result->funcArgs))
    return true;

  if (parseToken(TokenKind::LtEqGt, "expected '<=>'"))
    return true;

  if (parseIdentifier(result->accessorVar))
    return true;

  if (parseToken(TokenKind::Colon, "expected ':'"))
    return true;

  result->accessorType = std::make_unique<Type>(TypeKind::Integer, tok.loc);
  if (parseType(result->accessorType))
    return true;

  // accessor_body: begin accessors end;
  if (parseKeyword("begin", "expected 'begin'"))
    return true;

  // Parse getter/setter pairs
  while (!tok.isKeyword("end") && !tok.is(TokenKind::Eof)) {
    bool isReadonly = consumeIfKeyword("readonly");

    if (tok.isKeyword("getter")) {
      consumeToken();
      result->getterReadonly = isReadonly;
      if (parseStmtList(result->getterBody))
        return true;
      if (parseKeyword("end", "expected 'end'"))
        return true;
      if (parseSemicolon())
        return true;
    } else if (tok.isKeyword("setter")) {
      consumeToken();
      if (parseStmtList(result->setterBody))
        return true;
      if (parseKeyword("end", "expected 'end'"))
        return true;
      if (parseSemicolon())
        return true;
    } else {
      return emitError("expected 'getter' or 'setter'");
    }
  }

  if (parseKeyword("end", "expected 'end'"))
    return true;
  return parseSemicolon();
}

ParseResult Parser::parseTypeDecl(DeclPtr &result) {
  SourceLocation loc = tok.loc;
  consumeToken(); // 'type'

  result = std::make_unique<Decl>(DeclKind::TypeDecl, loc);

  if (parseIdentifier(result->name))
    return true;

  if (consumeIfKeyword("of")) {
    result->typeExpr = std::make_unique<Type>(TypeKind::Integer, tok.loc);

    // ty_decl: ty | enumeration | record | exception
    if (tok.isKeyword("enumeration")) {
      consumeToken();
      result->typeExpr = std::make_unique<Type>(TypeKind::Enumeration, loc);
      if (parseToken(TokenKind::LBrace, "expected '{'"))
        return true;
      // Parse comma-separated identifiers with optional trailing comma
      do {
        std::string id;
        if (parseIdentifier(id))
          return true;
        result->typeExpr->fieldNames.push_back(std::move(id));
      } while (consumeIf(TokenKind::Comma) &&
               !tok.is(TokenKind::RBrace));
      if (parseToken(TokenKind::RBrace, "expected '}'"))
        return true;
    } else if (tok.isKeyword("record")) {
      consumeToken();
      result->typeExpr = std::make_unique<Type>(TypeKind::Record, tok.loc);
      // fields: { typed_identifier, ... }
      if (parseToken(TokenKind::LBrace, "expected '{'"))
        return true;
      if (!tok.is(TokenKind::RBrace) && !consumeIf(TokenKind::Minus)) {
        do {
          std::string fname;
          if (parseIdentifier(fname))
            return true;
          if (parseToken(TokenKind::Colon, "expected ':'"))
            return true;
          auto ftype = std::make_unique<Type>(TypeKind::Integer, tok.loc);
          if (parseType(ftype))
            return true;
          result->typeExpr->fieldNames.push_back(std::move(fname));
          result->typeExpr->elements.push_back(std::move(ftype));
        } while (consumeIf(TokenKind::Comma) &&
                 !tok.is(TokenKind::RBrace));
      }
      if (parseToken(TokenKind::RBrace, "expected '}'"))
        return true;
    } else if (tok.isKeyword("exception")) {
      consumeToken();
      result->typeExpr = std::make_unique<Type>(TypeKind::Exception, tok.loc);
      if (parseToken(TokenKind::LBrace, "expected '{'"))
        return true;
      if (!tok.is(TokenKind::RBrace) && !consumeIf(TokenKind::Minus)) {
        do {
          std::string fname;
          if (parseIdentifier(fname))
            return true;
          if (parseToken(TokenKind::Colon, "expected ':'"))
            return true;
          auto ftype = std::make_unique<Type>(TypeKind::Integer, tok.loc);
          if (parseType(ftype))
            return true;
          result->typeExpr->fieldNames.push_back(std::move(fname));
          result->typeExpr->elements.push_back(std::move(ftype));
        } while (consumeIf(TokenKind::Comma) &&
                 !tok.is(TokenKind::RBrace));
      }
      if (parseToken(TokenKind::RBrace, "expected '}'"))
        return true;
    } else {
      if (parseType(result->typeExpr))
        return true;
    }

    // Optional subtype
    if (tok.isKeyword("subtypes")) {
      consumeToken();
      if (parseIdentifier(result->subtypeName))
        return true;
      if (consumeIfKeyword("with")) {
        if (parseToken(TokenKind::LBrace, "expected '{'"))
          return true;
        while (!tok.is(TokenKind::RBrace) && !tok.is(TokenKind::Eof))
          consumeToken();
        if (parseToken(TokenKind::RBrace, "expected '}'"))
          return true;
      }
    }

    return parseSemicolon();
  }

  // type ID subtypes Parent;
  if (tok.isKeyword("subtypes")) {
    consumeToken();
    if (parseIdentifier(result->subtypeName))
      return true;
    // Inherit structure from the supertype.
    result->typeExpr = std::make_unique<Type>(TypeKind::Named, result->loc);
    result->typeExpr->name = result->subtypeName;
    if (consumeIfKeyword("with")) {
      if (parseToken(TokenKind::LBrace, "expected '{'"))
        return true;
      while (!tok.is(TokenKind::RBrace) && !tok.is(TokenKind::Eof))
        consumeToken();
      if (parseToken(TokenKind::RBrace, "expected '}'"))
        return true;
    }
    return parseSemicolon();
  }

  return emitError("expected 'of' or 'subtypes' in type declaration");
}

ParseResult Parser::parseGlobalDecl(DeclPtr &result) {
  SourceLocation loc = tok.loc;
  std::string kw(tok.spelling);
  consumeToken();

  DeclKind dk;
  if (kw == "let")
    dk = DeclKind::GlobalLet;
  else if (kw == "constant")
    dk = DeclKind::GlobalConst;
  else if (kw == "config")
    dk = DeclKind::Config;
  else
    dk = DeclKind::GlobalVar;

  result = std::make_unique<Decl>(dk, loc);

  // Handle 'var clist2(ID) as_ty ;'
  if (dk == DeclKind::GlobalVar && tok.is(TokenKind::Identifier) &&
      !tok.isKeyword("bits") && !tok.isKeyword("integer")) {
    // Could be a simple var ID : ty or var (ID, ID) : ty
    // Try parsing as identifier first
  }

  if (parseIdentifier(result->name))
    return true;

  // Optional type annotation
  if (consumeIf(TokenKind::Colon)) {
    result->varType = std::make_unique<Type>(TypeKind::Integer, tok.loc);
    if (parseType(result->varType))
      return true;
  }

  // Optional initializer
  if (consumeIf(TokenKind::Eq)) {
    if (parseExpr(result->varInit))
      return true;
  }

  return parseSemicolon();
}

//===----------------------------------------------------------------------===//
// Function components
//===----------------------------------------------------------------------===//

ParseResult Parser::parseParamsOpt(std::vector<Param> &result) {
  if (!tok.is(TokenKind::LBrace))
    return false;
  consumeToken();
  if (tok.is(TokenKind::RBrace)) {
    consumeToken();
    return false;
  }
  do {
    Param p;
    if (parseIdentifier(p.name))
      return true;
    if (consumeIf(TokenKind::Colon)) {
      p.type = std::make_unique<Type>(TypeKind::Integer, tok.loc);
      if (parseType(p.type))
        return true;
    }
    result.push_back(std::move(p));
  } while (consumeIf(TokenKind::Comma));
  return parseToken(TokenKind::RBrace, "expected '}'");
}

ParseResult Parser::parseFuncArgs(std::vector<Param> &result) {
  if (!tok.is(TokenKind::LParen))
    return false;
  consumeToken();
  if (tok.is(TokenKind::RParen)) {
    consumeToken();
    return false;
  }
  do {
    Param p;
    if (parseIdentifier(p.name))
      return true;
    if (parseToken(TokenKind::Colon, "expected ':'"))
      return true;
    p.type = std::make_unique<Type>(TypeKind::Integer, tok.loc);
    if (parseType(p.type))
      return true;
    result.push_back(std::move(p));
  } while (consumeIf(TokenKind::Comma));
  return parseToken(TokenKind::RParen, "expected ')'");
}

ParseResult Parser::parseReturnType(TypePtr &result) {
  if (!consumeIf(TokenKind::EqGt))
    return false;
  result = std::make_unique<Type>(TypeKind::Integer, tok.loc);
  return parseType(result);
}

ParseResult Parser::parseFuncBody(std::vector<StmtPtr> &result) {
  if (parseKeyword("begin", "expected 'begin'"))
    return true;
  if (parseStmtList(result))
    return true;
  if (parseKeyword("end", "expected 'end'"))
    return true;
  return parseSemicolon();
}

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

ParseResult Parser::parseType(TypePtr &result) {
  SourceLocation loc = tok.loc;

  if (consumeIfKeyword("integer")) {
    result = std::make_unique<Type>(TypeKind::Integer, loc);
    if (tok.is(TokenKind::LBrace)) {
      if (parseConstraintKind(result->constraints, result->pendingConstraint))
        return true;
    }
    return false;
  }

  if (consumeIfKeyword("real")) {
    result = std::make_unique<Type>(TypeKind::Real, loc);
    return false;
  }

  if (consumeIfKeyword("boolean")) {
    result = std::make_unique<Type>(TypeKind::Boolean, loc);
    return false;
  }

  if (consumeIfKeyword("string")) {
    result = std::make_unique<Type>(TypeKind::String, loc);
    return false;
  }

  if (consumeIfKeyword("bit")) {
    result = std::make_unique<Type>(TypeKind::Bit, loc);
    return false;
  }

  if (consumeIfKeyword("bits")) {
    result = std::make_unique<Type>(TypeKind::Bits, loc);
    if (parseToken(TokenKind::LParen, "expected '('"))
      return true;
    if (parseExpr(result->width))
      return true;
    if (parseToken(TokenKind::RParen, "expected ')'"))
      return true;
    // Optional bitfields
    if (tok.is(TokenKind::LBrace)) {
      // Skip bitfield parsing for now -- consume balanced braces
      int depth = 0;
      do {
        if (tok.is(TokenKind::LBrace))
          depth++;
        else if (tok.is(TokenKind::RBrace))
          depth--;
        consumeToken();
      } while (depth > 0 && !tok.is(TokenKind::Eof));
    }
    return false;
  }

  if (tok.isKeyword("array")) {
    consumeToken();
    result = std::make_unique<Type>(TypeKind::Array, loc);
    if (parseToken(TokenKind::DoubleBracket, "expected '[['"))
      return true;
    if (parseExpr(result->arraySize))
      return true;
    if (parseToken(TokenKind::RBracket, "expected ']'"))
      return true;
    if (parseToken(TokenKind::RBracket, "expected ']'"))
      return true;
    if (parseKeyword("of", "expected 'of'"))
      return true;
    result->elementType = std::make_unique<Type>(TypeKind::Integer, tok.loc);
    return parseType(result->elementType);
  }

  // Tuple type: (ty, ty, ...)
  if (tok.is(TokenKind::LParen)) {
    consumeToken();
    result = std::make_unique<Type>(TypeKind::Tuple, loc);
    auto first = std::make_unique<Type>(TypeKind::Integer, tok.loc);
    if (parseType(first))
      return true;
    result->elements.push_back(std::move(first));
    while (consumeIf(TokenKind::Comma)) {
      auto elem = std::make_unique<Type>(TypeKind::Integer, tok.loc);
      if (parseType(elem))
        return true;
      result->elements.push_back(std::move(elem));
    }
    if (parseToken(TokenKind::RParen, "expected ')'"))
      return true;
    // If only one element, unwrap
    if (result->elements.size() == 1) {
      result = std::move(result->elements[0]);
    }
    return false;
  }

  // collection fields
  if (tok.isKeyword("collection")) {
    consumeToken();
    result = std::make_unique<Type>(TypeKind::Record, loc);
    if (parseToken(TokenKind::LBrace, "expected '{'"))
      return true;
    if (!tok.is(TokenKind::RBrace) && !consumeIf(TokenKind::Minus)) {
      do {
        std::string fname;
        if (parseIdentifier(fname))
          return true;
        if (parseToken(TokenKind::Colon, "expected ':'"))
          return true;
        auto ftype = std::make_unique<Type>(TypeKind::Integer, tok.loc);
        if (parseType(ftype))
          return true;
        result->fieldNames.push_back(std::move(fname));
        result->elements.push_back(std::move(ftype));
      } while (consumeIf(TokenKind::Comma) && !tok.is(TokenKind::RBrace));
    }
    return parseToken(TokenKind::RBrace, "expected '}'");
  }

  // Named type
  if (tok.is(TokenKind::Identifier)) {
    result = std::make_unique<Type>(TypeKind::Named, loc);
    result->name = std::string(tok.spelling);
    consumeToken();
    return false;
  }

  return emitError("expected type");
}

ParseResult
Parser::parseConstraintKind(std::vector<Type::Constraint> &result,
                            bool &pending) {
  if (parseToken(TokenKind::LBrace, "expected '{'"))
    return true;

  if (consumeIf(TokenKind::RBrace)) {
    pending = true;
    return false;
  }

  do {
    Type::Constraint c;
    if (parseExpr(c.lo))
      return true;
    if (consumeIf(TokenKind::DotDot)) {
      if (parseExpr(c.hi))
        return true;
    }
    result.push_back(std::move(c));
  } while (consumeIf(TokenKind::Comma));

  return parseToken(TokenKind::RBrace, "expected '}'");
}

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

ParseResult Parser::parseStmtList(std::vector<StmtPtr> &result) {
  while (!tok.isKeyword("end") && !tok.isKeyword("else") &&
         !tok.isKeyword("elsif") && !tok.isKeyword("when") &&
         !tok.isKeyword("otherwise") && !tok.isKeyword("catch") &&
         !tok.isKeyword("until") && !tok.isKeyword("getter") &&
         !tok.isKeyword("setter") && !tok.is(TokenKind::Eof)) {
    StmtPtr stmt;
    if (parseStmt(stmt))
      return true;
    result.push_back(std::move(stmt));
  }
  return false;
}

ParseResult Parser::parseStmt(StmtPtr &result) {
  SourceLocation loc = tok.loc;

  // if
  if (consumeIfKeyword("if")) {
    result = std::make_unique<Stmt>(StmtKind::If, loc);
    if (parseExpr(result->cond))
      return true;
    if (parseKeyword("then", "expected 'then'"))
      return true;
    if (parseStmtList(result->thenBody))
      return true;
    if (parseSElse(result->elseBody))
      return true;
    if (parseKeyword("end", "expected 'end'"))
      return true;
    return parseSemicolon();
  }

  // case
  if (consumeIfKeyword("case")) {
    result = std::make_unique<Stmt>(StmtKind::Case, loc);
    if (parseExpr(result->caseExpr))
      return true;
    if (parseKeyword("of", "expected 'of'"))
      return true;

    while (tok.isKeyword("when")) {
      consumeToken();
      CaseAlt alt;
      // Parse pattern list: patterns can be exprs, ranges, sets, or discard
      do {
        ExprPtr pat;
        // Pattern set: { pattern, ... } or !{ pattern, ... }
        if (tok.is(TokenKind::Bang) || tok.is(TokenKind::LBrace)) {
          bool negated = consumeIf(TokenKind::Bang);
          if (parseToken(TokenKind::LBrace, "expected '{'"))
            return true;
          pat = std::make_unique<Expr>(ExprKind::InSet, tok.loc);
          pat->boolValue = negated;
          do {
            ExprPtr elem;
            if (parseExpr(elem))
              return true;
            if (consumeIf(TokenKind::DotDot)) {
              auto range = std::make_unique<Expr>(ExprKind::Binary, tok.loc);
              range->binaryOp = BinaryOp::In;
              range->lhs = std::move(elem);
              if (parseExpr(range->rhs))
                return true;
              elem = std::move(range);
            }
            pat->elements.push_back(std::move(elem));
          } while (consumeIf(TokenKind::Comma));
          if (parseToken(TokenKind::RBrace, "expected '}'"))
            return true;
        } else if (tok.is(TokenKind::LParen)) {
          // Tuple pattern: (pat1, pat2, ...) — parse each element as a
          // pattern so that negated sets (!{...}) work inside tuples.
          consumeToken();
          pat = std::make_unique<Expr>(ExprKind::Tuple, tok.loc);
          do {
            ExprPtr elem;
            if (tok.is(TokenKind::Bang) || tok.is(TokenKind::LBrace)) {
              bool neg = consumeIf(TokenKind::Bang);
              if (parseToken(TokenKind::LBrace, "expected '{'"))
                return true;
              elem = std::make_unique<Expr>(ExprKind::InSet, tok.loc);
              elem->boolValue = neg;
              do {
                ExprPtr inner;
                if (parseExpr(inner))
                  return true;
                elem->elements.push_back(std::move(inner));
              } while (consumeIf(TokenKind::Comma));
              if (parseToken(TokenKind::RBrace, "expected '}'"))
                return true;
            } else if (tok.is(TokenKind::Minus) &&
                       (lexer.peek().is(TokenKind::Comma) ||
                        lexer.peek().is(TokenKind::RParen))) {
              elem = std::make_unique<Expr>(ExprKind::Ident, tok.loc);
              elem->name = "-";
              consumeToken();
            } else {
              if (parseExpr(elem))
                return true;
            }
            pat->elements.push_back(std::move(elem));
          } while (consumeIf(TokenKind::Comma));
          if (parseToken(TokenKind::RParen, "expected ')'"))
            return true;
        } else if (tok.is(TokenKind::Minus) &&
                   (lexer.peek().is(TokenKind::Comma) ||
                    lexer.peek().is(TokenKind::EqGt) ||
                    lexer.peek().isKeyword("where"))) {
          // Discard pattern
          pat = std::make_unique<Expr>(ExprKind::Ident, tok.loc);
          pat->name = "-";
          consumeToken();
        } else {
          if (parseExpr(pat))
            return true;
          // Range pattern: expr ".." expr
          if (consumeIf(TokenKind::DotDot)) {
            auto range = std::make_unique<Expr>(ExprKind::Binary, tok.loc);
            range->binaryOp = BinaryOp::In;
            range->lhs = std::move(pat);
            if (parseExpr(range->rhs))
              return true;
            pat = std::move(range);
          }
        }
        alt.patterns.push_back(std::move(pat));
      } while (consumeIf(TokenKind::Comma));

      if (consumeIfKeyword("where")) {
        if (parseExpr(alt.whereClause))
          return true;
      }

      if (parseToken(TokenKind::EqGt, "expected '=>'"))
        return true;
      if (parseStmtList(alt.body))
        return true;
      result->alts.push_back(std::move(alt));
    }

    if (consumeIfKeyword("otherwise")) {
      if (consumeIf(TokenKind::EqGt)) {
        // otherwise => stmt_list
      }
      if (parseStmtList(result->otherwise))
        return true;
    }

    if (parseKeyword("end", "expected 'end'"))
      return true;
    return parseSemicolon();
  }

  // while
  if (consumeIfKeyword("while")) {
    result = std::make_unique<Stmt>(StmtKind::While, loc);
    if (parseExpr(result->cond))
      return true;
    if (consumeIfKeyword("looplimit")) {
      if (parseExpr(result->forLimit))
        return true;
    }
    if (parseKeyword("do", "expected 'do'"))
      return true;
    if (parseStmtList(result->loopBody))
      return true;
    if (parseKeyword("end", "expected 'end'"))
      return true;
    return parseSemicolon();
  }

  // for
  if (consumeIfKeyword("for")) {
    result = std::make_unique<Stmt>(StmtKind::For, loc);
    if (parseIdentifier(result->forVar))
      return true;
    if (parseToken(TokenKind::Eq, "expected '='"))
      return true;
    if (parseExpr(result->forStart))
      return true;
    result->forDown = tok.isKeyword("downto");
    if (!consumeIfKeyword("to") && !consumeIfKeyword("downto"))
      return emitError("expected 'to' or 'downto'");
    if (parseExpr(result->forEnd))
      return true;
    if (consumeIfKeyword("looplimit")) {
      if (parseExpr(result->forLimit))
        return true;
    }
    if (parseKeyword("do", "expected 'do'"))
      return true;
    if (parseStmtList(result->forBody))
      return true;
    if (parseKeyword("end", "expected 'end'"))
      return true;
    return parseSemicolon();
  }

  // repeat
  if (consumeIfKeyword("repeat")) {
    result = std::make_unique<Stmt>(StmtKind::Repeat, loc);
    if (parseStmtList(result->loopBody))
      return true;
    if (parseKeyword("until", "expected 'until'"))
      return true;
    if (parseExpr(result->cond))
      return true;
    if (consumeIfKeyword("looplimit")) {
      if (parseExpr(result->forLimit))
        return true;
    }
    return parseSemicolon();
  }

  // try
  if (consumeIfKeyword("try")) {
    result = std::make_unique<Stmt>(StmtKind::Try, loc);
    if (parseStmtList(result->tryBody))
      return true;
    if (parseKeyword("catch", "expected 'catch'"))
      return true;
    while (tok.isKeyword("when")) {
      consumeToken();
      Catcher c;
      // when ID : ty => stmts  or  when ty => stmts
      if (tok.is(TokenKind::Identifier) && lexer.peek().is(TokenKind::Colon)) {
        if (parseIdentifier(c.name))
          return true;
        consumeToken(); // ':'
      }
      c.type = std::make_unique<Type>(TypeKind::Integer, tok.loc);
      if (parseType(c.type))
        return true;
      if (parseToken(TokenKind::EqGt, "expected '=>'"))
        return true;
      if (parseStmtList(c.body))
        return true;
      result->catchers.push_back(std::move(c));
    }
    if (consumeIfKeyword("otherwise")) {
      if (consumeIf(TokenKind::EqGt)) {
      }
      std::vector<StmtPtr> otherwiseBody;
      if (parseStmtList(otherwiseBody))
        return true;
      // Store as catcher with empty type
      Catcher c;
      c.body = std::move(otherwiseBody);
      result->catchers.push_back(std::move(c));
    }
    if (parseKeyword("end", "expected 'end'"))
      return true;
    return parseSemicolon();
  }

  // return
  if (consumeIfKeyword("return")) {
    result = std::make_unique<Stmt>(StmtKind::Return, loc);
    if (!tok.is(TokenKind::Semicolon)) {
      if (parseExpr(result->init))
        return true;
    }
    return parseSemicolon();
  }

  // assert
  if (consumeIfKeyword("assert")) {
    result = std::make_unique<Stmt>(StmtKind::Assert, loc);
    if (parseExpr(result->cond))
      return true;
    return parseSemicolon();
  }

  // pass
  if (consumeIfKeyword("pass")) {
    result = std::make_unique<Stmt>(StmtKind::Pass, loc);
    return parseSemicolon();
  }

  // unreachable
  if (consumeIfKeyword("unreachable")) {
    result = std::make_unique<Stmt>(StmtKind::Unreachable, loc);
    return parseSemicolon();
  }

  // throw
  if (consumeIfKeyword("throw")) {
    result = std::make_unique<Stmt>(StmtKind::Throw, loc);
    if (parseExpr(result->init))
      return true;
    return parseSemicolon();
  }

  // print / println
  if (tok.isKeyword("print") || tok.isKeyword("println")) {
    bool isLn = tok.isKeyword("println");
    consumeToken();
    result = std::make_unique<Stmt>(StmtKind::Print, loc);
    result->printLn = isLn;
    while (!tok.is(TokenKind::Semicolon) && !tok.is(TokenKind::Eof)) {
      ExprPtr arg;
      if (parseExpr(arg))
        return true;
      result->printArgs.push_back(std::move(arg));
      if (!consumeIf(TokenKind::Comma))
        break;
    }
    return parseSemicolon();
  }

  // pragma
  if (consumeIfKeyword("pragma")) {
    result = std::make_unique<Stmt>(StmtKind::Pragma, loc);
    if (parseIdentifier(result->pragmaName))
      return true;
    while (!tok.is(TokenKind::Semicolon) && !tok.is(TokenKind::Eof))
      consumeToken();
    return parseSemicolon();
  }

  // let / constant / var declarations
  if (tok.isKeyword("let") || tok.isKeyword("constant") ||
      tok.isKeyword("var")) {
    std::string kw(tok.spelling);
    consumeToken();

    StmtKind sk;
    if (kw == "let")
      sk = StmtKind::LetDecl;
    else if (kw == "constant")
      sk = StmtKind::ConstDecl;
    else
      sk = StmtKind::VarDecl;

    result = std::make_unique<Stmt>(sk, loc);

    // Multi-var: var a, b : ty;
    // Peek ahead: if identifier followed by comma, parse as multi-var
    if (sk == StmtKind::VarDecl && tok.is(TokenKind::Identifier)) {
      // Check if this is "ID , ID ... : ty"
      auto peeked = lexer.peek();
      if (peeked.is(TokenKind::Comma)) {
        do {
          std::string id;
          if (parseIdentifier(id))
            return true;
          result->declNames.push_back(std::move(id));
        } while (consumeIf(TokenKind::Comma));

        if (parseToken(TokenKind::Colon, "expected ':'"))
          return true;
        result->type = std::make_unique<Type>(TypeKind::Integer, tok.loc);
        if (parseType(result->type))
          return true;
        return parseSemicolon();
      }
    }

    // Tuple destructuring: var (a, b) : ty = expr
    if (tok.is(TokenKind::LParen)) {
      consumeToken();
      do {
        std::string id;
        if (tok.is(TokenKind::Minus)) {
          consumeToken();
          id = "-";
        } else {
          if (parseIdentifier(id))
            return true;
        }
        result->declNames.push_back(std::move(id));
      } while (consumeIf(TokenKind::Comma));
      if (parseToken(TokenKind::RParen, "expected ')'"))
        return true;
    } else {
      if (parseIdentifier(result->name))
        return true;
    }

    // Optional type
    if (consumeIf(TokenKind::Colon)) {
      result->type = std::make_unique<Type>(TypeKind::Integer, tok.loc);
      if (parseType(result->type))
        return true;
    }

    // Initializer
    if (consumeIf(TokenKind::Eq)) {
      if (parseExpr(result->init))
        return true;
    }

    return parseSemicolon();
  }

  // "(" at statement start is always a tuple destructuring lexpr
  if (tok.is(TokenKind::LParen)) {
    ExprPtr lhs;
    if (parseLExpr(lhs))
      return true;
    if (parseToken(TokenKind::Eq, "expected '='"))
      return true;
    result = std::make_unique<Stmt>(StmtKind::Assign, loc);
    result->lhs = std::move(lhs);
    if (parseExpr(result->rhs))
      return true;
    return parseSemicolon();
  }

  // "-" at statement start is a discard lexpr
  if (tok.is(TokenKind::Minus)) {
    ExprPtr lhs;
    if (parseLExpr(lhs))
      return true;
    if (parseToken(TokenKind::Eq, "expected '='"))
      return true;
    result = std::make_unique<Stmt>(StmtKind::Assign, loc);
    result->lhs = std::move(lhs);
    if (parseExpr(result->rhs))
      return true;
    return parseSemicolon();
  }

  // Everything else: expression (could be call or assignment)
  ExprPtr expr;
  if (parseExpr(expr))
    return true;

  if (consumeIf(TokenKind::Eq)) {
    result = std::make_unique<Stmt>(StmtKind::Assign, loc);
    result->lhs = std::move(expr);
    if (parseExpr(result->rhs))
      return true;
    return parseSemicolon();
  }

  // Expression statement (call)
  result = std::make_unique<Stmt>(StmtKind::Call, loc);
  result->init = std::move(expr);
  return parseSemicolon();
}

ParseResult Parser::parseSElse(std::vector<StmtPtr> &result) {
  if (consumeIfKeyword("elsif")) {
    auto ifStmt = std::make_unique<Stmt>(StmtKind::If, tok.loc);
    if (parseExpr(ifStmt->cond))
      return true;
    if (parseKeyword("then", "expected 'then'"))
      return true;
    if (parseStmtList(ifStmt->thenBody))
      return true;
    if (parseSElse(ifStmt->elseBody))
      return true;
    result.push_back(std::move(ifStmt));
    return false;
  }

  if (consumeIfKeyword("else")) {
    return parseStmtList(result);
  }

  return false;
}

//===----------------------------------------------------------------------===//
// Left-hand side expressions
//===----------------------------------------------------------------------===//

// lexpr → "-"
//       | basic_lexpr
//       | "(" clist2(discard_or_basic_lexpr) ")"
//       | ID "." "[" clist2(ID) "]"
//       | ID "." "(" clist2(discard_or_identifier) ")"
ParseResult Parser::parseLExpr(ExprPtr &result) {
  SourceLocation loc = tok.loc;

  // "-" (discard)
  if (tok.is(TokenKind::Minus) && !tok.is(TokenKind::LParen)) {
    // Check it's standalone discard, not unary minus
    auto next = lexer.peek();
    if (next.is(TokenKind::Eq) || next.is(TokenKind::Semicolon)) {
      consumeToken();
      result = std::make_unique<Expr>(ExprKind::Ident, loc);
      result->name = "-";
      return false;
    }
  }

  // "(" clist2(discard_or_basic_lexpr) ")"
  if (tok.is(TokenKind::LParen)) {
    consumeToken();
    result = std::make_unique<Expr>(ExprKind::Tuple, loc);
    do {
      if (tok.is(TokenKind::Minus) &&
          (lexer.peek().is(TokenKind::Comma) ||
           lexer.peek().is(TokenKind::RParen))) {
        auto discard = std::make_unique<Expr>(ExprKind::Ident, tok.loc);
        discard->name = "-";
        consumeToken();
        result->elements.push_back(std::move(discard));
      } else {
        ExprPtr elem;
        if (parseBasicLExpr(elem))
          return true;
        result->elements.push_back(std::move(elem));
      }
    } while (consumeIf(TokenKind::Comma));
    return parseToken(TokenKind::RParen, "expected ')'");
  }

  // basic_lexpr, possibly followed by "." "[" ... "]" or "." "(" ... ")"
  if (parseBasicLExpr(result))
    return true;

  // ID "." "[" clist2(ID) "]"
  if (tok.is(TokenKind::Dot)) {
    auto next = lexer.peek();
    if (next.is(TokenKind::LBracket) || next.is(TokenKind::LParen)) {
      consumeToken(); // "."
      auto field = std::make_unique<Expr>(ExprKind::Field, tok.loc);
      field->lhs = std::move(result);

      if (tok.is(TokenKind::LBracket)) {
        consumeToken();
        do {
          std::string id;
          if (parseIdentifier(id))
            return true;
          field->fieldNames.push_back(std::move(id));
        } while (consumeIf(TokenKind::Comma));
        if (parseToken(TokenKind::RBracket, "expected ']'"))
          return true;
      } else {
        // "(" clist2(discard_or_identifier) ")"
        consumeToken();
        do {
          std::string id;
          if (tok.is(TokenKind::Minus)) {
            consumeToken();
            id = "-";
          } else {
            if (parseIdentifier(id))
              return true;
          }
          field->fieldNames.push_back(std::move(id));
        } while (consumeIf(TokenKind::Comma));
        if (parseToken(TokenKind::RParen, "expected ')'"))
          return true;
      }
      result = std::move(field);
    }
  }

  return false;
}

// basic_lexpr → ID access
//             | ID access slices
// access → ε | "." ID access | "[[" expr "]]" access
ParseResult Parser::parseBasicLExpr(ExprPtr &result) {
  SourceLocation loc = tok.loc;

  if (tok.isNot(TokenKind::Identifier))
    return emitError("expected identifier in left-hand side");

  result = std::make_unique<Expr>(ExprKind::Ident, loc);
  result->name = std::string(tok.spelling);
  consumeToken();

  // Parse access chain: .field and [[index]]
  if (parseAccess(result, result))
    return true;

  // Optional slices
  if (tok.is(TokenKind::LBracket)) {
    auto sliceExpr = std::make_unique<Expr>(ExprKind::Slice, tok.loc);
    sliceExpr->lhs = std::move(result);
    if (parseSlices(sliceExpr->slices))
      return true;
    result = std::move(sliceExpr);
  }

  return false;
}

// access → ε | "." ID access | "[[" expr "]]" access
ParseResult Parser::parseAccess(ExprPtr &base, ExprPtr &result) {
  while (true) {
    if (tok.is(TokenKind::Dot) && lexer.peek().is(TokenKind::Identifier)) {
      // Check it's not "." "[" or "." "(" (those are handled in parseLExpr)
      auto afterDot = lexer.peek();
      if (afterDot.is(TokenKind::LBracket) || afterDot.is(TokenKind::LParen))
        break;

      consumeToken(); // "."
      auto field = std::make_unique<Expr>(ExprKind::Field, tok.loc);
      field->lhs = std::move(result);
      if (parseIdentifier(field->fieldName))
        return true;
      result = std::move(field);
      continue;
    }

    if (tok.is(TokenKind::DoubleBracket)) {
      consumeToken();
      auto acc = std::make_unique<Expr>(ExprKind::ArrayAccess, tok.loc);
      acc->lhs = std::move(result);
      if (parseExpr(acc->rhs))
        return true;
      if (parseToken(TokenKind::RBracket, "expected ']'"))
        return true;
      if (parseToken(TokenKind::RBracket, "expected ']'"))
        return true;
      result = std::move(acc);
      continue;
    }

    break;
  }
  return false;
}

//===----------------------------------------------------------------------===//
// Expressions (Pratt parser)
//===----------------------------------------------------------------------===//

// Precedence levels (higher = binds tighter)
// From DDI0626 Section 6.6:
//  1: || && ==> <=> as
//  2: == !=
//  3: > >= < <=
//  4: + - OR AND XOR :: ++
//  5: * DIV DIVRM / MOD << >>
//  6: ^
//  7: unary (handled separately)
//  8: . [ [[ (postfix, handled separately)

int Parser::getBinopPrec() const {
  if (tok.is(TokenKind::PipePipe) || tok.is(TokenKind::AmpAmp) ||
      tok.is(TokenKind::EqEqGt) || tok.is(TokenKind::LtEqGt) ||
      tok.isKeyword("as"))
    return 1;
  if (tok.is(TokenKind::EqEq) || tok.is(TokenKind::BangEq))
    return 2;
  if (tok.is(TokenKind::Gt) || tok.is(TokenKind::GtEq) ||
      tok.is(TokenKind::Lt) || tok.is(TokenKind::LtEq))
    return 3;
  if (tok.is(TokenKind::Plus) || tok.is(TokenKind::Minus) ||
      tok.isKeyword("OR") || tok.isKeyword("AND") ||
      tok.isKeyword("XOR") || tok.is(TokenKind::DoubleColon) ||
      tok.is(TokenKind::PlusPlus))
    return 4;
  if (tok.is(TokenKind::Star) || tok.isKeyword("DIV") ||
      tok.isKeyword("DIVRM") || tok.is(TokenKind::Slash) ||
      tok.isKeyword("MOD") || tok.is(TokenKind::LtLt) ||
      tok.is(TokenKind::GtGt))
    return 5;
  if (tok.is(TokenKind::Caret))
    return 6;
  if (tok.isKeyword("IN"))
    return 2; // same precedence as == / !=
  return -1;
}

BinaryOp Parser::getBinop() const {
  if (tok.is(TokenKind::Plus))        return BinaryOp::Add;
  if (tok.is(TokenKind::Minus))       return BinaryOp::Sub;
  if (tok.is(TokenKind::Star))        return BinaryOp::Mul;
  if (tok.is(TokenKind::Slash))       return BinaryOp::Div;
  if (tok.is(TokenKind::Caret))       return BinaryOp::Exp;
  if (tok.is(TokenKind::LtLt))        return BinaryOp::Shl;
  if (tok.is(TokenKind::GtGt))        return BinaryOp::Shr;
  if (tok.is(TokenKind::DoubleColon)) return BinaryOp::Concat;
  if (tok.is(TokenKind::PlusPlus))    return BinaryOp::Append;
  if (tok.is(TokenKind::EqEq))        return BinaryOp::Eq;
  if (tok.is(TokenKind::BangEq))      return BinaryOp::Ne;
  if (tok.is(TokenKind::Lt))          return BinaryOp::Lt;
  if (tok.is(TokenKind::LtEq))        return BinaryOp::Le;
  if (tok.is(TokenKind::Gt))          return BinaryOp::Gt;
  if (tok.is(TokenKind::GtEq))        return BinaryOp::Ge;
  if (tok.is(TokenKind::PipePipe))    return BinaryOp::BoolOr;
  if (tok.is(TokenKind::AmpAmp))      return BinaryOp::BoolAnd;
  if (tok.is(TokenKind::EqEqGt))      return BinaryOp::Implies;
  if (tok.is(TokenKind::LtEqGt))      return BinaryOp::Iff;
  if (tok.isKeyword("AND"))           return BinaryOp::And;
  if (tok.isKeyword("OR"))            return BinaryOp::Or;
  if (tok.isKeyword("XOR"))           return BinaryOp::Xor;
  if (tok.isKeyword("DIV"))           return BinaryOp::Div;
  if (tok.isKeyword("DIVRM"))         return BinaryOp::DivRM;
  if (tok.isKeyword("MOD"))           return BinaryOp::Mod;
  if (tok.isKeyword("IN"))            return BinaryOp::In;
  return BinaryOp::Add; // unreachable
}

bool Parser::isBinop() const { return getBinopPrec() >= 0; }

bool Parser::isUnop() const {
  return tok.is(TokenKind::Bang) || tok.is(TokenKind::Minus) ||
         tok.isKeyword("NOT");
}

ParseResult Parser::parseExpr(ExprPtr &result) {
  return parseExprPrec(result, 0);
}

ParseResult Parser::parseExprPrec(ExprPtr &result, int minPrec) {
  if (parsePrimaryExpr(result))
    return true;

  while (true) {
    // Postfix: . field
    if (tok.is(TokenKind::Dot)) {
      consumeToken();
      auto field = std::make_unique<Expr>(ExprKind::Field, tok.loc);
      field->lhs = std::move(result);

      if (tok.is(TokenKind::LBracket)) {
        // .[ clist2(ID) ]
        consumeToken();
        do {
          std::string id;
          if (parseIdentifier(id))
            return true;
          field->fieldNames.push_back(std::move(id));
        } while (consumeIf(TokenKind::Comma));
        if (parseToken(TokenKind::RBracket, "expected ']'"))
          return true;
      } else if (tok.is(TokenKind::LParen)) {
        // .( clist2(discard_or_identifier) )
        consumeToken();
        do {
          std::string id;
          if (tok.is(TokenKind::Minus)) {
            consumeToken();
            id = "-";
          } else {
            if (parseIdentifier(id))
              return true;
          }
          field->fieldNames.push_back(std::move(id));
        } while (consumeIf(TokenKind::Comma));
        if (parseToken(TokenKind::RParen, "expected ')'"))
          return true;
      } else {
        if (parseIdentifier(field->fieldName))
          return true;
      }
      result = std::move(field);
      continue;
    }

    // Postfix: slices [expr, expr:expr, ...]
    if (tok.is(TokenKind::LBracket)) {
      auto sliceExpr = std::make_unique<Expr>(ExprKind::Slice, tok.loc);
      sliceExpr->lhs = std::move(result);
      if (parseSlices(sliceExpr->slices))
        return true;
      result = std::move(sliceExpr);
      continue;
    }

    // Postfix: [[expr]]
    if (tok.is(TokenKind::DoubleBracket)) {
      consumeToken();
      auto acc = std::make_unique<Expr>(ExprKind::ArrayAccess, tok.loc);
      acc->lhs = std::move(result);
      if (parseExpr(acc->rhs))
        return true;
      if (parseToken(TokenKind::RBracket, "expected ']'"))
        return true;
      if (parseToken(TokenKind::RBracket, "expected ']'"))
        return true;
      result = std::move(acc);
      continue;
    }

    // 'as' type cast
    if (tok.isKeyword("as") && 1 >= minPrec) {
      consumeToken();
      if (tok.is(TokenKind::LBrace)) {
        // as constraint_kind
        auto cast = std::make_unique<Expr>(ExprKind::AsConstraint, tok.loc);
        cast->lhs = std::move(result);
        cast->asType = std::make_unique<Type>(TypeKind::Integer, tok.loc);
        if (parseConstraintKind(cast->asType->constraints,
                                cast->asType->pendingConstraint))
          return true;
        result = std::move(cast);
      } else {
        auto cast = std::make_unique<Expr>(ExprKind::AsCast, tok.loc);
        cast->lhs = std::move(result);
        cast->asType = std::make_unique<Type>(TypeKind::Integer, tok.loc);
        if (parseType(cast->asType))
          return true;
        result = std::move(cast);
      }
      continue;
    }

    // IN pattern_set
    if (tok.isKeyword("IN") && 2 >= minPrec) {
      consumeToken();
      auto inExpr = std::make_unique<Expr>(ExprKind::InSet, tok.loc);
      inExpr->lhs = std::move(result);
      // Parse pattern_set: {pattern_list} or !{pattern_list}
      if (consumeIf(TokenKind::Bang)) {
        inExpr->boolValue = true; // negated
      }
      if (parseToken(TokenKind::LBrace, "expected '{'"))
        return true;
      do {
        ExprPtr pat;
        if (parseExpr(pat))
          return true;
        // pattern can include ".." for ranges
        if (consumeIf(TokenKind::DotDot)) {
          auto range = std::make_unique<Expr>(ExprKind::Binary, tok.loc);
          range->binaryOp = BinaryOp::In; // reuse as range marker
          range->lhs = std::move(pat);
          if (parseExpr(range->rhs))
            return true;
          pat = std::move(range);
        }
        inExpr->elements.push_back(std::move(pat));
      } while (consumeIf(TokenKind::Comma));
      if (parseToken(TokenKind::RBrace, "expected '}'"))
        return true;
      result = std::move(inExpr);
      continue;
    }

    // Binary operators
    int prec = getBinopPrec();
    if (prec < minPrec)
      break;

    BinaryOp op = getBinop();
    consumeToken();

    auto binExpr = std::make_unique<Expr>(ExprKind::Binary, tok.loc);
    binExpr->binaryOp = op;
    binExpr->lhs = std::move(result);
    if (parseExprPrec(binExpr->rhs, prec + 1))
      return true;
    result = std::move(binExpr);
  }

  return false;
}

ParseResult Parser::parsePrimaryExpr(ExprPtr &result) {
  SourceLocation loc = tok.loc;

  // Literals
  if (tok.is(TokenKind::IntLit)) {
    result = std::make_unique<Expr>(ExprKind::IntLit, loc);
    result->litValue = std::string(tok.spelling);
    consumeToken();
    return false;
  }

  if (tok.is(TokenKind::RealLit)) {
    result = std::make_unique<Expr>(ExprKind::RealLit, loc);
    result->litValue = std::string(tok.spelling);
    consumeToken();
    return false;
  }

  if (tok.is(TokenKind::BoolLit)) {
    result = std::make_unique<Expr>(ExprKind::BoolLit, loc);
    result->boolValue = (tok.spelling == "TRUE");
    consumeToken();
    return false;
  }

  if (tok.is(TokenKind::BitvectorLit)) {
    result = std::make_unique<Expr>(ExprKind::BitvectorLit, loc);
    result->litValue = std::string(tok.spelling);
    consumeToken();
    return false;
  }

  if (tok.is(TokenKind::MaskLit)) {
    result = std::make_unique<Expr>(ExprKind::MaskLit, loc);
    result->litValue = std::string(tok.spelling);
    consumeToken();
    return false;
  }

  if (tok.is(TokenKind::StringLit)) {
    result = std::make_unique<Expr>(ExprKind::StringLit, loc);
    result->litValue = std::string(tok.spelling);
    consumeToken();
    return false;
  }

  // Unary operators
  if (isUnop()) {
    UnaryOp op;
    if (tok.is(TokenKind::Bang))
      op = UnaryOp::BoolNot;
    else if (tok.is(TokenKind::Minus))
      op = UnaryOp::Neg;
    else
      op = UnaryOp::Not;
    consumeToken();

    result = std::make_unique<Expr>(ExprKind::Unary, loc);
    result->unaryOp = op;
    // BoolNot (!) consumes at precedence 2 so that IN expressions are
    // included: `! x IN {a,b}` parses as `!(x IN {a,b})`.
    // Neg (-) and Not (NOT) bind tighter than all binary operators.
    int unaryPrec = (op == UnaryOp::BoolNot) ? 2 : 7;
    if (parseExprPrec(result->operand, unaryPrec))
      return true;
    return false;
  }

  // if expr then expr else expr
  if (consumeIfKeyword("if")) {
    result = std::make_unique<Expr>(ExprKind::Conditional, loc);
    if (parseExpr(result->cond))
      return true;
    if (parseKeyword("then", "expected 'then'"))
      return true;
    if (parseExpr(result->thenExpr))
      return true;
    if (parseKeyword("else", "expected 'else'"))
      return true;
    if (parseExpr(result->elseExpr))
      return true;
    return false;
  }

  // ARBITRARY : ty
  if (consumeIfKeyword("ARBITRARY")) {
    result = std::make_unique<Expr>(ExprKind::Arbitrary, loc);
    if (parseToken(TokenKind::Colon, "expected ':'"))
      return true;
    result->asType = std::make_unique<Type>(TypeKind::Integer, tok.loc);
    return parseType(result->asType);
  }

  // Parenthesized expr or tuple
  if (tok.is(TokenKind::LParen)) {
    consumeToken();

    // Empty tuple not valid, parse first expr
    ExprPtr first;
    if (parseExpr(first))
      return true;

    if (consumeIf(TokenKind::Comma)) {
      // Tuple
      result = std::make_unique<Expr>(ExprKind::Tuple, loc);
      result->elements.push_back(std::move(first));
      do {
        ExprPtr elem;
        if (parseExpr(elem))
          return true;
        result->elements.push_back(std::move(elem));
      } while (consumeIf(TokenKind::Comma));
    } else {
      // Parenthesized expression
      result = std::make_unique<Expr>(ExprKind::Paren, loc);
      result->operand = std::move(first);
    }

    return parseToken(TokenKind::RParen, "expected ')'");
  }

  // Identifier, call, or record literal
  if (tok.is(TokenKind::Identifier))
    return parseCallOrIdent(result);

  return emitError("expected expression");
}

ParseResult Parser::parseCallOrIdent(ExprPtr &result) {
  SourceLocation loc = tok.loc;
  std::string name;
  if (parseIdentifier(name))
    return true;

  // ID { ... } -- type params or record literal
  if (tok.is(TokenKind::LBrace)) {
    consumeToken();

    // Record literal: ID { field = expr, ... } or ID { - }
    if (tok.is(TokenKind::Minus)) {
      consumeToken();
      if (parseToken(TokenKind::RBrace, "expected '}'"))
        return true;
      result = std::make_unique<Expr>(ExprKind::Unknown, loc);
      result->name = std::move(name);
      return false;
    }

    // Could be params {expr, ...} or field assignments {name = expr, ...}
    // Disambiguate: if second token is '=', it's field assignments
    // If '}' follows, it's empty params
    if (tok.is(TokenKind::RBrace)) {
      consumeToken();
      // ID {} -- empty type params, might be followed by (args)
      result = std::make_unique<Expr>(ExprKind::Call, loc);
      result->callee = std::move(name);
      if (tok.is(TokenKind::LParen)) {
        consumeToken();
        if (!tok.is(TokenKind::RParen)) {
          do {
            ExprPtr arg;
            if (parseExpr(arg))
              return true;
            result->args.push_back(std::move(arg));
          } while (consumeIf(TokenKind::Comma));
        }
        if (parseToken(TokenKind::RParen, "expected ')'"))
          return true;
      }
      return false;
    }

    // Parse first item to disambiguate
    // Check if it looks like "ID =" (field assignment)
    if (tok.is(TokenKind::Identifier) && lexer.peek().is(TokenKind::Eq)) {
      // Record literal
      result = std::make_unique<Expr>(ExprKind::Record, loc);
      result->name = std::move(name);
      do {
        std::string fname;
        if (parseIdentifier(fname))
          return true;
        if (parseToken(TokenKind::Eq, "expected '='"))
          return true;
        ExprPtr val;
        if (parseExpr(val))
          return true;
        result->assignNames.push_back(std::move(fname));
        result->elements.push_back(std::move(val));
      } while (consumeIf(TokenKind::Comma));
      return parseToken(TokenKind::RBrace, "expected '}'");
    }

    // Type parameters: ID { expr, ... } possibly followed by (args)
    result = std::make_unique<Expr>(ExprKind::Call, loc);
    result->callee = std::move(name);
    do {
      ExprPtr param;
      if (parseExpr(param))
        return true;
      result->params.push_back(std::move(param));
    } while (consumeIf(TokenKind::Comma));
    if (parseToken(TokenKind::RBrace, "expected '}'"))
      return true;

    // Optional args
    if (tok.is(TokenKind::LParen)) {
      consumeToken();
      if (!tok.is(TokenKind::RParen)) {
        do {
          ExprPtr arg;
          if (parseExpr(arg))
            return true;
          result->args.push_back(std::move(arg));
        } while (consumeIf(TokenKind::Comma));
      }
      if (parseToken(TokenKind::RParen, "expected ')'"))
        return true;
    }
    return false;
  }

  // ID (args) -- function call
  if (tok.is(TokenKind::LParen)) {
    consumeToken();
    result = std::make_unique<Expr>(ExprKind::Call, loc);
    result->callee = std::move(name);
    if (!tok.is(TokenKind::RParen)) {
      do {
        ExprPtr arg;
        if (parseExpr(arg))
          return true;
        result->args.push_back(std::move(arg));
      } while (consumeIf(TokenKind::Comma));
    }
    return parseToken(TokenKind::RParen, "expected ')'");
  }

  // Plain identifier
  result = std::make_unique<Expr>(ExprKind::Ident, loc);
  result->name = std::move(name);
  return false;
}

ParseResult Parser::parseSlices(std::vector<Slice> &result) {
  if (parseToken(TokenKind::LBracket, "expected '['"))
    return true;
  do {
    Slice s;
    if (parseSlice(s))
      return true;
    result.push_back(std::move(s));
  } while (consumeIf(TokenKind::Comma));
  return parseToken(TokenKind::RBracket, "expected ']'");
}

ParseResult Parser::parseSlice(Slice &result) {
  // :expr  (UpTo)
  if (consumeIf(TokenKind::Colon)) {
    result.kind = Slice::UpTo;
    return parseExpr(result.hi);
  }

  if (parseExpr(result.lo))
    return true;

  if (consumeIf(TokenKind::Colon)) {
    result.kind = Slice::Range;
    return parseExpr(result.hi);
  }

  if (consumeIf(TokenKind::PlusColon)) {
    result.kind = Slice::PlusWidth;
    return parseExpr(result.hi);
  }

  if (consumeIf(TokenKind::StarColon)) {
    result.kind = Slice::StarWidth;
    return parseExpr(result.hi);
  }

  result.kind = Slice::Single;
  return false;
}

} // namespace aslkit
