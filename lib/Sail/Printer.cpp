//===- Printer.cpp - Printer for Sail ASTs --------------------------------===//
//
// The printer follows sail-plugin/dump.ml exactly, so that its output can be
// compared with the dump that the plugin writes.
//
//===----------------------------------------------------------------------===//

#include "isakit/Sail/Printer.h"
#include "isakit/Sail/Reader.h"

#include "llvm/Support/Casting.h"
#include "llvm/Support/Format.h"

using namespace isakit::sail;
using llvm::ArrayRef;
using llvm::cast;
using llvm::StringRef;

namespace {

class Printer {
public:
  Printer(llvm::raw_ostream &os, const Program &program)
      : os(os), program(program) {}

  void print();

private:
  llvm::raw_ostream &os;
  const Program &program;

  template <typename T, typename F> void list(ArrayRef<T> elements, F print) {
    os << '[';
    for (size_t i = 0; i < elements.size(); ++i) {
      if (i)
        os << ' ';
      print(elements[i]);
    }
    os << ']';
  }

  void string(StringRef text);
  void integer(const Integer &value);
  void boolean(bool value) { os << (value ? "true" : "false"); }
  void id(const Id &id);
  void kindedId(const KindedId &var);
  void location(const Location &loc);
  void attrData(const AttrData &data);
  void attrs(ArrayRef<Attribute> attributes);
  void annot(const Annotation &annot);
  void defAnnot(const DefAnnot &annot);

  void type(const Type *type);
  void typeArg(const TypeArg *arg);
  void nexp(const Nexp *nexp);
  void constraint(const Constraint *constraint);
  void quant(ArrayRef<QuantItem> items);
  void scheme(const TypeScheme &scheme);
  void typeAnnot(const TypeScheme *scheme);

  void lit(const Lit &lit);
  void value(const Value *value);
  void typPat(const TypPat *typPat);
  void structName(bool hasName, const Id &name);

  void pat(const Pat *pat);
  void exp(const Exp *exp);
  void optionalExp(const Exp *exp);
  void pexp(const PExp *pexp);
  void fexp(const FExp *fexp);
  void lexp(const LExp *lexp);
  void mpexp(const MPExp *mpexp);
  void funcl(const Funcl *funcl);
  void mapcl(const Mapcl *mapcl);
  void funDef(const FunDef *fun);
  void typeUnion(const TypeUnion &tu);
  void recordField(const RecordField &field);
  void indexRange(const IndexRange *range);
  void typeDef(const TypeDef *td);
  void valSpec(const ValSpec *spec);
  void scattered(const Scattered *sd);
  void def(const Def *def);
  void defDesc(const Def *def);
};

void Printer::string(StringRef text) {
  os << '"';
  for (unsigned char c : text) {
    if (c == '\\')
      os << "\\\\";
    else if (c == '"')
      os << "\\\"";
    else if (c == '\n')
      os << "\\n";
    else if (c == '\t')
      os << "\\t";
    else if (c < 0x20 || c >= 0x7f)
      os << "\\x" << llvm::format_hex_no_prefix(c, 2);
    else
      os << c;
  }
  os << '"';
}

void Printer::integer(const Integer &value) {
  if (value.isBig())
    os << value.big;
  else
    os << value.value;
}

void Printer::id(const Id &id) {
  switch (id.kind) {
  case Id::Kind::Name:
    os << id.name;
    return;
  case Id::Kind::Operator:
    os << "(operator ";
    string(id.name);
    os << ')';
    return;
  case Id::Kind::AndBool:
    os << "(and_bool)";
    return;
  case Id::Kind::OrBool:
    os << "(or_bool)";
    return;
  }
}

static StringRef varKindName(VarKind kind) {
  switch (kind) {
  case VarKind::Type:
    return "Type";
  case VarKind::Int:
    return "Int";
  case VarKind::Bool:
    return "Bool";
  }
  return "";
}

void Printer::kindedId(const KindedId &var) {
  os << '(' << varKindName(var.kind) << ' ' << var.kid << ')';
}

void Printer::location(const Location &loc) {
  string(program.getFiles()[loc.file]);
  os << ':' << loc.startLine << ':' << loc.startCol << '-' << loc.endLine << ':'
     << loc.endCol;
}

void Printer::attrData(const AttrData &data) {
  switch (data.kind) {
  case AttrData::Kind::Object:
    os << "(object ";
    list(data.fields, [&](const AttrField &field) {
      os << '(';
      string(field.key);
      os << ' ';
      attrData(*field.value);
      os << ')';
    });
    os << ')';
    return;
  case AttrData::Kind::List:
    os << "(list ";
    list(data.elements, [&](const AttrData *element) { attrData(*element); });
    os << ')';
    return;
  case AttrData::Kind::Num:
    integer(data.num);
    return;
  case AttrData::Kind::String:
    string(data.string);
    return;
  case AttrData::Kind::Bool:
    boolean(data.boolean);
    return;
  }
}

void Printer::attrs(ArrayRef<Attribute> attributes) {
  os << '$';
  list(attributes, [&](const Attribute &attr) {
    os << '(';
    string(attr.name);
    os << ' ';
    if (attr.data)
      attrData(*attr.data);
    else
      os << '_';
    os << ')';
  });
}

void Printer::annot(const Annotation &annot) {
  if (annot.loc.isKnown()) {
    os << " @";
    location(annot.loc);
  }
  if (annot.type) {
    os << " :";
    type(annot.type);
  }
  if (!annot.attrs.empty()) {
    os << ' ';
    attrs(annot.attrs);
  }
  if (!annot.inst.empty()) {
    os << " !";
    list(annot.inst, [&](const TypeBinding &binding) {
      os << '(' << binding.kid << ' ';
      type(binding.type);
      os << ')';
    });
  }
}

void Printer::defAnnot(const DefAnnot &annot) {
  os << '{';
  bool first = true;
  auto separate = [&] {
    if (!first)
      os << ' ';
    first = false;
  };
  if (annot.loc.isKnown()) {
    separate();
    os << '@';
    location(annot.loc);
  }
  if (annot.hasDoc) {
    separate();
    os << "doc " << (annot.doc.isLine ? "line " : "block ");
    string(annot.doc.contents);
  }
  if (!annot.attrs.empty()) {
    separate();
    attrs(annot.attrs);
  }
  if (annot.isPrivate) {
    separate();
    os << "private";
  }
  os << '}';
}

void Printer::type(const Type *t) {
  switch (t->kind) {
  case Type::Kind::InternalUnknown:
    os << '?';
    return;
  case Type::Kind::Id:
    id(t->id);
    return;
  case Type::Kind::Var:
    os << t->kid;
    return;
  case Type::Kind::Fn:
    os << "(fn ";
    list(t->types, [&](const Type *arg) { type(arg); });
    os << ' ';
    type(t->result);
    os << ')';
    return;
  case Type::Kind::Bidir:
    os << "(bidir ";
    type(t->types[0]);
    os << ' ';
    type(t->types[1]);
    os << ')';
    return;
  case Type::Kind::Tuple:
    os << "(tuple ";
    list(t->types, [&](const Type *element) { type(element); });
    os << ')';
    return;
  case Type::Kind::App:
    os << "(app ";
    id(t->id);
    os << ' ';
    list(t->args, [&](const TypeArg *arg) { typeArg(arg); });
    os << ')';
    return;
  case Type::Kind::Exist:
    os << "(exist ";
    list(t->vars, [&](const KindedId &var) { kindedId(var); });
    os << ' ';
    constraint(t->constraint);
    os << ' ';
    type(t->result);
    os << ')';
    return;
  }
}

void Printer::typeArg(const TypeArg *arg) {
  switch (arg->kind) {
  case TypeArg::Kind::Nexp:
    os << "(nexp ";
    nexp(arg->nexp);
    break;
  case TypeArg::Kind::Type:
    os << "(type ";
    type(arg->type);
    break;
  case TypeArg::Kind::Bool:
    os << "(bool ";
    constraint(arg->constraint);
    break;
  }
  os << ')';
}

void Printer::nexp(const Nexp *n) {
  auto binary = [&](StringRef op) {
    os << '(' << op << ' ';
    nexp(n->lhs);
    os << ' ';
    nexp(n->rhs);
    os << ')';
  };
  switch (n->kind) {
  case Nexp::Kind::Id:
    os << "(id ";
    id(n->id);
    os << ')';
    return;
  case Nexp::Kind::Var:
    os << n->kid;
    return;
  case Nexp::Kind::Constant:
    integer(n->constant);
    return;
  case Nexp::Kind::App:
    os << "(app ";
    id(n->id);
    os << ' ';
    list(n->args, [&](const Nexp *arg) { nexp(arg); });
    os << ')';
    return;
  case Nexp::Kind::If:
    os << "(if ";
    constraint(n->cond);
    os << ' ';
    nexp(n->lhs);
    os << ' ';
    nexp(n->rhs);
    os << ')';
    return;
  case Nexp::Kind::Times:
    binary("*");
    return;
  case Nexp::Kind::Sum:
    binary("+");
    return;
  case Nexp::Kind::Minus:
    binary("-");
    return;
  case Nexp::Kind::Exp:
    os << "(2^ ";
    nexp(n->lhs);
    os << ')';
    return;
  case Nexp::Kind::Neg:
    os << "(neg ";
    nexp(n->lhs);
    os << ')';
    return;
  }
}

void Printer::constraint(const Constraint *c) {
  using K = Constraint::Kind;
  auto args = [&](StringRef op) {
    os << '(' << op << ' ';
    typeArg(c->lhsArg);
    os << ' ';
    typeArg(c->rhsArg);
    os << ')';
  };
  auto nexps = [&](StringRef op) {
    os << '(' << op << ' ';
    nexp(c->lhsNexp);
    os << ' ';
    nexp(c->rhsNexp);
    os << ')';
  };
  auto constraints = [&](StringRef op) {
    os << '(' << op << ' ';
    constraint(c->lhs);
    os << ' ';
    constraint(c->rhs);
    os << ')';
  };
  switch (c->kind) {
  case K::Equal:
    args("==");
    return;
  case K::NotEqual:
    args("!=");
    return;
  case K::Ge:
    nexps(">=");
    return;
  case K::Gt:
    nexps(">");
    return;
  case K::Le:
    nexps("<=");
    return;
  case K::Lt:
    nexps("<");
    return;
  case K::Set:
    os << "(in ";
    nexp(c->lhsNexp);
    os << ' ';
    list(c->set, [&](const Integer &value) { integer(value); });
    os << ')';
    return;
  case K::And:
    constraints("&");
    return;
  case K::Or:
    constraints("|");
    return;
  case K::App:
    os << "(app ";
    id(c->id);
    os << ' ';
    list(c->args, [&](const TypeArg *arg) { typeArg(arg); });
    os << ')';
    return;
  case K::Id:
    os << "(id ";
    id(c->id);
    os << ')';
    return;
  case K::Var:
    os << c->kid;
    return;
  case K::True:
    os << "true";
    return;
  case K::False:
    os << "false";
    return;
  }
}

void Printer::quant(ArrayRef<QuantItem> items) {
  list(items, [&](const QuantItem &item) {
    if (item.isConstraint) {
      os << "(constraint ";
      constraint(item.constraint);
      os << ')';
    } else {
      kindedId(item.var);
    }
  });
}

void Printer::scheme(const TypeScheme &s) {
  os << "(scheme ";
  quant(s.quant);
  os << ' ';
  type(s.type);
  os << ')';
}

void Printer::typeAnnot(const TypeScheme *s) {
  if (s)
    scheme(*s);
  else
    os << '_';
}

void Printer::lit(const Lit &l) {
  switch (l.kind) {
  case Lit::Kind::Unit:
    os << "L_unit";
    return;
  case Lit::Kind::True:
    os << "L_true";
    return;
  case Lit::Kind::False:
    os << "L_false";
    return;
  case Lit::Kind::Num:
    os << "(L_num ";
    integer(l.num);
    os << ')';
    return;
  case Lit::Kind::Hex:
    os << "(L_hex ";
    string(l.text);
    os << ')';
    return;
  case Lit::Kind::Bin:
    os << "(L_bin ";
    string(l.text);
    os << ')';
    return;
  case Lit::Kind::String:
    os << "(L_string ";
    string(l.text);
    os << ')';
    return;
  case Lit::Kind::Real:
    os << "(L_real ";
    integer(l.num);
    os << ' ';
    integer(l.den);
    os << ')';
    return;
  }
}

void Printer::value(const Value *v) {
  using K = Value::Kind;
  auto values = [&](StringRef name) {
    os << '(' << name << ' ';
    list(v->elements, [&](const Value *element) { value(element); });
    os << ')';
  };
  switch (v->kind) {
  case K::Bitvector:
    os << "(V_bitvector ";
    string(v->text);
    os << ')';
    return;
  case K::Vector:
    values("V_vector");
    return;
  case K::List:
    values("V_list");
    return;
  case K::Int:
    os << "(V_int ";
    integer(v->num);
    os << ')';
    return;
  case K::Real:
    os << "(V_real ";
    integer(v->num);
    os << ' ';
    integer(v->den);
    os << ')';
    return;
  case K::Bool:
    os << "(V_bool ";
    boolean(v->boolean);
    os << ')';
    return;
  case K::Tuple:
    values("V_tuple");
    return;
  case K::Unit:
    os << "V_unit";
    return;
  case K::String:
    os << "(V_string ";
    string(v->text);
    os << ')';
    return;
  case K::Ref:
    os << "(V_ref ";
    id(v->id);
    os << ')';
    return;
  case K::Member:
    os << "(V_member ";
    id(v->id);
    os << ')';
    return;
  case K::Ctor:
    os << "(V_ctor ";
    id(v->id);
    os << ' ';
    list(v->elements, [&](const Value *element) { value(element); });
    os << ')';
    return;
  case K::Record:
    os << "(V_record ";
    list(v->fields, [&](const ValueField &field) {
      os << '(';
      id(field.id);
      os << ' ';
      value(field.value);
      os << ')';
    });
    os << ')';
    return;
  }
}

void Printer::typPat(const TypPat *tp) {
  switch (tp->kind) {
  case TypPat::Kind::Wild:
    os << "TP_wild";
    return;
  case TypPat::Kind::Var:
    os << "(TP_var " << tp->kid << ')';
    return;
  case TypPat::Kind::App:
    os << "(TP_app ";
    id(tp->id);
    os << ' ';
    list(tp->args, [&](const TypPat *arg) { typPat(arg); });
    os << ')';
    return;
  }
}

void Printer::structName(bool hasName, const Id &name) {
  if (hasName)
    id(name);
  else
    os << '_';
}

static StringRef patName(Pat::Kind kind, bool mapping) {
  using K = Pat::Kind;
  switch (kind) {
  case K::Lit:
    return mapping ? "MP_lit" : "P_lit";
  case K::Wild:
    return "P_wild";
  case K::Or:
    return "P_or";
  case K::Not:
    return "P_not";
  case K::As:
    return mapping ? "MP_as" : "P_as";
  case K::Typ:
    return mapping ? "MP_typ" : "P_typ";
  case K::Id:
    return mapping ? "MP_id" : "P_id";
  case K::Var:
    return "P_var";
  case K::App:
    return mapping ? "MP_app" : "P_app";
  case K::Vector:
    return mapping ? "MP_vector" : "P_vector";
  case K::VectorConcat:
    return mapping ? "MP_vector_concat" : "P_vector_concat";
  case K::VectorSubrange:
    return mapping ? "MP_vector_subrange" : "P_vector_subrange";
  case K::Tuple:
    return mapping ? "MP_tuple" : "P_tuple";
  case K::List:
    return mapping ? "MP_list" : "P_list";
  case K::Cons:
    return mapping ? "MP_cons" : "P_cons";
  case K::StringAppend:
    return mapping ? "MP_string_append" : "P_string_append";
  case K::Struct:
    return mapping ? "MP_struct" : "P_struct";
  }
  return "";
}

void Printer::pat(const Pat *p) {
  using K = Pat::Kind;
  os << '(' << patName(p->kind, p->isMapping);
  switch (p->kind) {
  case K::Lit:
    os << ' ';
    lit(cast<LitPat>(p)->lit);
    break;
  case K::Wild:
    break;
  case K::Or:
  case K::Cons: {
    auto *b = cast<BinaryPat>(p);
    os << ' ';
    pat(b->lhs);
    os << ' ';
    pat(b->rhs);
    break;
  }
  case K::Not:
    os << ' ';
    pat(cast<NotPat>(p)->pat);
    break;
  case K::As: {
    auto *a = cast<AsPat>(p);
    os << ' ';
    pat(a->pat);
    os << ' ';
    id(a->id);
    break;
  }
  case K::Typ: {
    auto *t = cast<TypPatNode>(p);
    os << ' ';
    if (p->isMapping) {
      pat(t->pat);
      os << ' ';
      type(t->type);
    } else {
      type(t->type);
      os << ' ';
      pat(t->pat);
    }
    break;
  }
  case K::Id:
    os << ' ';
    id(cast<IdPat>(p)->id);
    break;
  case K::Var: {
    auto *v = cast<VarPat>(p);
    os << ' ';
    pat(v->pat);
    os << ' ';
    typPat(v->typPat);
    break;
  }
  case K::App: {
    auto *a = cast<AppPat>(p);
    os << ' ';
    id(a->id);
    os << ' ';
    list(a->args, [&](const Pat *arg) { pat(arg); });
    break;
  }
  case K::Vector:
  case K::VectorConcat:
  case K::Tuple:
  case K::List:
  case K::StringAppend:
    os << ' ';
    list(cast<ListPat>(p)->elements, [&](const Pat *e) { pat(e); });
    break;
  case K::VectorSubrange: {
    auto *v = cast<VectorSubrangePat>(p);
    os << ' ';
    id(v->id);
    os << ' ';
    integer(v->high);
    os << ' ';
    integer(v->low);
    break;
  }
  case K::Struct: {
    auto *s = cast<StructPat>(p);
    os << ' ';
    structName(s->hasName, s->name);
    os << ' ';
    list(s->fields, [&](const FieldPat &field) {
      os << '(';
      id(field.field);
      os << ' ';
      pat(field.pat);
      os << ')';
    });
    if (!p->isMapping) {
      os << ' ';
      boolean(s->wildcard);
    }
    break;
  }
  }
  annot(p->annot);
  os << ')';
}

static StringRef expName(Exp::Kind kind) {
  using K = Exp::Kind;
  switch (kind) {
  case K::Block:
    return "E_block";
  case K::Id:
    return "E_id";
  case K::Lit:
    return "E_lit";
  case K::Typ:
    return "E_typ";
  case K::App:
    return "E_app";
  case K::Tuple:
    return "E_tuple";
  case K::If:
    return "E_if";
  case K::Loop:
    return "E_loop";
  case K::For:
    return "E_for";
  case K::Vector:
    return "E_vector";
  case K::VectorAppend:
    return "E_vector_append";
  case K::List:
    return "E_list";
  case K::Cons:
    return "E_cons";
  case K::Struct:
    return "E_struct";
  case K::StructUpdate:
    return "E_struct_update";
  case K::Field:
    return "E_field";
  case K::Match:
    return "E_match";
  case K::Let:
    return "E_let";
  case K::Assign:
    return "E_assign";
  case K::Sizeof:
    return "E_sizeof";
  case K::Return:
    return "E_return";
  case K::Exit:
    return "E_exit";
  case K::Config:
    return "E_config";
  case K::Ref:
    return "E_ref";
  case K::Throw:
    return "E_throw";
  case K::Try:
    return "E_try";
  case K::Assert:
    return "E_assert";
  case K::Var:
    return "E_var";
  case K::Undef:
    return "E_undef";
  case K::InternalPlet:
    return "E_internal_plet";
  case K::InternalReturn:
    return "E_internal_return";
  case K::InternalValue:
    return "E_internal_value";
  case K::InternalAssume:
    return "E_internal_assume";
  case K::Constraint:
    return "E_constraint";
  }
  return "";
}

void Printer::optionalExp(const Exp *e) {
  if (e)
    exp(e);
  else
    os << '_';
}

void Printer::exp(const Exp *e) {
  using K = Exp::Kind;
  os << '(' << expName(e->kind);
  auto exps = [&](ArrayRef<Exp *> elements) {
    os << ' ';
    list(elements, [&](const Exp *element) { exp(element); });
  };
  auto field = [&](const Exp *child) {
    os << ' ';
    exp(child);
  };
  switch (e->kind) {
  case K::Block:
  case K::Tuple:
  case K::Vector:
  case K::List:
    exps(cast<ListExp>(e)->elements);
    break;
  case K::Id:
  case K::Ref:
    os << ' ';
    id(cast<IdExp>(e)->id);
    break;
  case K::Lit:
    os << ' ';
    lit(cast<LitExp>(e)->lit);
    break;
  case K::Typ: {
    auto *t = cast<TypExp>(e);
    os << ' ';
    type(t->type);
    field(t->exp);
    break;
  }
  case K::App: {
    auto *a = cast<AppExp>(e);
    os << ' ';
    id(a->id);
    exps(a->args);
    break;
  }
  case K::If: {
    auto *i = cast<IfExp>(e);
    field(i->cond);
    field(i->thenExp);
    field(i->elseExp);
    break;
  }
  case K::Loop: {
    auto *l = cast<LoopExp>(e);
    os << (l->loop == LoopKind::While ? " while " : " until ");
    optionalExp(l->measure);
    field(l->cond);
    field(l->body);
    break;
  }
  case K::For: {
    auto *f = cast<ForExp>(e);
    os << ' ';
    id(f->var);
    field(f->from);
    field(f->to);
    field(f->step);
    os << (f->order == Order::Inc ? " inc" : " dec");
    field(f->body);
    break;
  }
  case K::VectorAppend:
  case K::Cons:
  case K::Assert: {
    auto *b = cast<BinaryExp>(e);
    field(b->lhs);
    field(b->rhs);
    break;
  }
  case K::Struct: {
    auto *s = cast<StructExp>(e);
    os << ' ';
    structName(s->hasName, s->name);
    os << ' ';
    list(s->fields, [&](const FExp *f) { fexp(f); });
    break;
  }
  case K::StructUpdate: {
    auto *s = cast<StructUpdateExp>(e);
    field(s->exp);
    os << ' ';
    list(s->fields, [&](const FExp *f) { fexp(f); });
    break;
  }
  case K::Field: {
    auto *f = cast<FieldExp>(e);
    field(f->exp);
    os << ' ';
    id(f->field);
    break;
  }
  case K::Match:
  case K::Try: {
    auto *m = cast<MatchExp>(e);
    field(m->exp);
    os << ' ';
    list(m->arms, [&](const PExp *arm) { pexp(arm); });
    break;
  }
  case K::Let:
  case K::InternalPlet: {
    auto *l = cast<LetExp>(e);
    os << ' ';
    pat(l->pat);
    field(l->value);
    field(l->body);
    break;
  }
  case K::Assign: {
    auto *a = cast<AssignExp>(e);
    os << ' ';
    lexp(a->lexp);
    field(a->value);
    break;
  }
  case K::Sizeof:
    os << ' ';
    nexp(cast<SizeofExp>(e)->nexp);
    break;
  case K::Return:
  case K::Exit:
  case K::Throw:
  case K::InternalReturn:
    field(cast<UnaryExp>(e)->exp);
    break;
  case K::Config:
    os << ' ';
    list(cast<ConfigExp>(e)->key, [&](StringRef part) { string(part); });
    break;
  case K::Var: {
    auto *v = cast<VarExp>(e);
    os << ' ';
    lexp(v->lexp);
    field(v->value);
    field(v->body);
    break;
  }
  case K::Undef:
    break;
  case K::InternalValue:
    os << ' ';
    value(cast<InternalValueExp>(e)->value);
    break;
  case K::InternalAssume: {
    auto *a = cast<InternalAssumeExp>(e);
    os << ' ';
    constraint(a->constraint);
    field(a->exp);
    break;
  }
  case K::Constraint:
    os << ' ';
    constraint(cast<ConstraintExp>(e)->constraint);
    break;
  }
  annot(e->annot);
  os << ')';
}

void Printer::pexp(const PExp *arm) {
  os << (arm->guard ? "(Pat_when " : "(Pat_exp ");
  pat(arm->pat);
  if (arm->guard) {
    os << ' ';
    exp(arm->guard);
  }
  os << ' ';
  exp(arm->body);
  annot(arm->annot);
  os << ')';
}

void Printer::fexp(const FExp *f) {
  os << "(FE_fexp ";
  id(f->field);
  os << ' ';
  exp(f->value);
  annot(f->annot);
  os << ')';
}

static StringRef lexpName(LExp::Kind kind) {
  using K = LExp::Kind;
  switch (kind) {
  case K::Id:
    return "LE_id";
  case K::Deref:
    return "LE_deref";
  case K::Typ:
    return "LE_typ";
  case K::Tuple:
    return "LE_tuple";
  case K::VectorConcat:
    return "LE_vector_concat";
  case K::Vector:
    return "LE_vector";
  case K::VectorRange:
    return "LE_vector_range";
  case K::Field:
    return "LE_field";
  }
  return "";
}

void Printer::lexp(const LExp *l) {
  using K = LExp::Kind;
  os << '(' << lexpName(l->kind) << ' ';
  switch (l->kind) {
  case K::Id:
    id(cast<IdLExp>(l)->id);
    break;
  case K::Deref:
    exp(cast<DerefLExp>(l)->exp);
    break;
  case K::Typ: {
    auto *t = cast<TypLExp>(l);
    type(t->type);
    os << ' ';
    id(t->id);
    break;
  }
  case K::Tuple:
  case K::VectorConcat:
    list(cast<ListLExp>(l)->elements, [&](const LExp *e) { lexp(e); });
    break;
  case K::Vector: {
    auto *v = cast<VectorLExp>(l);
    lexp(v->lexp);
    os << ' ';
    exp(v->index);
    break;
  }
  case K::VectorRange: {
    auto *v = cast<VectorRangeLExp>(l);
    lexp(v->lexp);
    os << ' ';
    exp(v->high);
    os << ' ';
    exp(v->low);
    break;
  }
  case K::Field: {
    auto *f = cast<FieldLExp>(l);
    lexp(f->lexp);
    os << ' ';
    id(f->field);
    break;
  }
  }
  annot(l->annot);
  os << ')';
}

void Printer::mpexp(const MPExp *arm) {
  os << (arm->guard ? "(MPat_when " : "(MPat_pat ");
  pat(arm->pat);
  if (arm->guard) {
    os << ' ';
    exp(arm->guard);
  }
  annot(arm->annot);
  os << ')';
}

void Printer::funcl(const Funcl *f) {
  os << "(FCL_funcl ";
  defAnnot(f->defAnnot);
  os << ' ';
  id(f->id);
  os << ' ';
  pexp(f->pexp);
  annot(f->annot);
  os << ')';
}

void Printer::mapcl(const Mapcl *m) {
  switch (m->kind) {
  case Mapcl::Kind::Bidir:
    os << "(MCL_bidir ";
    defAnnot(m->defAnnot);
    os << ' ';
    mpexp(m->left);
    os << ' ';
    mpexp(m->right);
    break;
  case Mapcl::Kind::Forwards:
  case Mapcl::Kind::Backwards:
    os << (m->kind == Mapcl::Kind::Forwards ? "(MCL_forwards "
                                            : "(MCL_backwards ");
    defAnnot(m->defAnnot);
    os << ' ';
    pexp(m->pexp);
    break;
  }
  annot(m->annot);
  os << ')';
}

void Printer::funDef(const FunDef *fun) {
  os << "(FD_function ";
  switch (fun->rec.kind) {
  case RecOpt::Kind::NonRec:
    os << "nonrec";
    break;
  case RecOpt::Kind::Rec:
    os << "rec";
    break;
  case RecOpt::Kind::Measure:
    os << "(measure ";
    pat(fun->rec.pat);
    os << ' ';
    exp(fun->rec.exp);
    os << ')';
    break;
  }
  os << ' ';
  typeAnnot(fun->typeAnnot);
  os << ' ';
  list(fun->clauses, [&](const Funcl *f) { funcl(f); });
  annot(fun->annot);
  os << ')';
}

void Printer::typeUnion(const TypeUnion &tu) {
  os << "(Tu_ty_id ";
  defAnnot(tu.defAnnot);
  os << ' ';
  type(tu.type);
  os << ' ';
  id(tu.id);
  os << ')';
}

void Printer::recordField(const RecordField &field) {
  os << "(field ";
  defAnnot(field.defAnnot);
  os << ' ';
  id(field.id);
  os << ' ';
  type(field.type);
  os << ')';
}

void Printer::indexRange(const IndexRange *range) {
  switch (range->kind) {
  case IndexRange::Kind::Single:
    os << "(BF_single ";
    nexp(range->high);
    break;
  case IndexRange::Kind::Range:
    os << "(BF_range ";
    nexp(range->high);
    os << ' ';
    nexp(range->low);
    break;
  case IndexRange::Kind::Concat:
    os << "(BF_concat ";
    indexRange(range->lhs);
    os << ' ';
    indexRange(range->rhs);
    break;
  }
  os << ')';
}

void Printer::typeDef(const TypeDef *td) {
  using K = TypeDef::Kind;
  switch (td->kind) {
  case K::Abbrev:
    os << "(TD_abbrev ";
    id(td->id);
    os << ' ';
    quant(td->quant);
    os << ' ';
    typeArg(td->abbrev);
    break;
  case K::Record:
    os << "(TD_record ";
    id(td->id);
    os << ' ';
    quant(td->quant);
    os << ' ';
    list(td->fields, [&](const RecordField &f) { recordField(f); });
    os << ' ';
    boolean(td->flag);
    break;
  case K::Variant:
    os << "(TD_variant ";
    id(td->id);
    os << ' ';
    quant(td->quant);
    os << ' ';
    list(td->unions, [&](const TypeUnion &tu) { typeUnion(tu); });
    os << ' ';
    boolean(td->flag);
    break;
  case K::Enum:
    os << "(TD_enum ";
    id(td->id);
    os << ' ';
    list(td->members, [&](const EnumMember &member) {
      os << "(member ";
      defAnnot(member.defAnnot);
      os << ' ';
      id(member.id);
      os << ')';
    });
    os << ' ';
    boolean(td->flag);
    break;
  case K::Abstract:
    os << "(TD_abstract ";
    id(td->id);
    os << ' ' << varKindName(td->abstractKind) << ' ';
    if (td->hasConfigKey)
      list(td->configKey, [&](StringRef part) { string(part); });
    else
      os << '_';
    break;
  case K::Bitfield:
    os << "(TD_bitfield ";
    id(td->id);
    os << ' ';
    type(td->bitfieldType);
    os << ' ';
    list(td->bitfields, [&](const BitfieldField &field) {
      os << "(bitfield_field ";
      defAnnot(field.defAnnot);
      os << ' ';
      id(field.id);
      os << ' ';
      indexRange(field.range);
      os << ')';
    });
    break;
  }
  annot(td->annot);
  os << ')';
}

void Printer::valSpec(const ValSpec *spec) {
  os << "(VS_val_spec ";
  scheme(spec->scheme);
  os << ' ';
  id(spec->id);
  os << ' ';
  if (spec->isExtern) {
    os << "(extern ";
    boolean(spec->pure);
    os << ' ';
    list(spec->bindings, [&](const ExternBinding &binding) {
      os << '(';
      string(binding.target);
      os << ' ';
      string(binding.name);
      os << ')';
    });
    os << ')';
  } else {
    os << '_';
  }
  annot(spec->annot);
  os << ')';
}

void Printer::scattered(const Scattered *sd) {
  using K = Scattered::Kind;
  switch (sd->kind) {
  case K::Function:
  case K::Mapping:
    os << (sd->kind == K::Function ? "(SD_function " : "(SD_mapping ");
    id(sd->id);
    os << ' ';
    typeAnnot(sd->typeAnnot);
    break;
  case K::Funcl:
    os << "(SD_funcl ";
    funcl(sd->funcl);
    break;
  case K::Variant:
    os << "(SD_variant ";
    id(sd->id);
    os << ' ';
    quant(sd->quant);
    break;
  case K::UnionClause:
    os << "(SD_unioncl ";
    id(sd->id);
    os << ' ';
    typeUnion(sd->unionClause);
    break;
  case K::InternalUnionRecord:
    os << "(SD_internal_unioncl_record ";
    id(sd->id);
    os << ' ';
    id(sd->recordId);
    os << ' ';
    quant(sd->quant);
    os << ' ';
    list(sd->fields, [&](const RecordField &f) { recordField(f); });
    break;
  case K::Mapcl:
    os << "(SD_mapcl ";
    id(sd->id);
    os << ' ';
    mapcl(sd->mapcl);
    break;
  case K::Enum:
    os << "(SD_enum ";
    id(sd->id);
    break;
  case K::EnumClause:
    os << "(SD_enumcl ";
    id(sd->id);
    os << ' ';
    id(sd->member);
    break;
  case K::End:
    os << "(SD_end ";
    id(sd->id);
    break;
  }
  annot(sd->annot);
  os << ')';
}

void Printer::def(const Def *d) {
  defAnnot(d->annot);
  os << ' ';
  defDesc(d);
}

void Printer::defDesc(const Def *d) {
  using K = Def::Kind;
  switch (d->kind) {
  case K::Type:
    os << "(DEF_type ";
    typeDef(cast<TypeDefDef>(d)->typeDef);
    break;
  case K::Constraint:
    os << "(DEF_constraint ";
    constraint(cast<ConstraintDef>(d)->constraint);
    break;
  case K::FunDef:
    os << "(DEF_fundef ";
    funDef(cast<FunDefDef>(d)->funDef);
    break;
  case K::MapDef: {
    auto *m = cast<MapDef>(d);
    os << "(DEF_mapdef ";
    id(m->id);
    os << ' ';
    typeAnnot(m->typeAnnot);
    os << ' ';
    list(m->clauses, [&](const Mapcl *c) { mapcl(c); });
    annot(m->mapAnnot);
    break;
  }
  case K::Impl:
    os << "(DEF_impl ";
    funcl(cast<ImplDef>(d)->funcl);
    break;
  case K::Let: {
    auto *l = cast<LetDef>(d);
    os << "(DEF_let ";
    pat(l->pat);
    os << ' ';
    exp(l->exp);
    break;
  }
  case K::Val:
    os << "(DEF_val ";
    valSpec(cast<ValDef>(d)->spec);
    break;
  case K::Outcome: {
    auto *o = cast<OutcomeDef>(d);
    os << "(DEF_outcome ";
    id(o->id);
    os << ' ';
    scheme(o->scheme);
    os << ' ';
    quant(o->params);
    os << ' ';
    list(o->defs, [&](const Def *nested) {
      os << '(';
      def(nested);
      os << ')';
    });
    break;
  }
  case K::Instantiation: {
    auto *i = cast<InstantiationDef>(d);
    os << "(DEF_instantiation ";
    id(i->id);
    os << ' ';
    list(i->substs, [&](const Subst &subst) {
      if (subst.isType) {
        os << "(IS_typ " << subst.kid << ' ';
        typeArg(subst.arg);
      } else {
        os << "(IS_id ";
        id(subst.from);
        os << ' ';
        id(subst.to);
      }
      os << ')';
    });
    annot(i->instAnnot);
    break;
  }
  case K::Fixity: {
    auto *f = cast<FixityDef>(d);
    static const char *const precs[] = {"infix", "infixl", "infixr"};
    os << "(DEF_fixity " << precs[static_cast<int>(f->prec)] << ' ';
    integer(f->level);
    os << ' ';
    id(f->id);
    break;
  }
  case K::Overload: {
    auto *o = cast<OverloadDef>(d);
    os << "(DEF_overload ";
    id(o->id);
    os << ' ';
    list(o->overloads, [&](const Id &overload) { id(overload); });
    break;
  }
  case K::Default:
    os << "(DEF_default "
       << (cast<DefaultDef>(d)->order == Order::Inc ? "inc" : "dec");
    break;
  case K::Scattered:
    os << "(DEF_scattered ";
    scattered(cast<ScatteredDef>(d)->scattered);
    break;
  case K::Measure: {
    auto *m = cast<MeasureDef>(d);
    os << "(DEF_measure ";
    id(m->id);
    os << ' ';
    pat(m->pat);
    os << ' ';
    exp(m->exp);
    break;
  }
  case K::LoopMeasures: {
    auto *l = cast<LoopMeasuresDef>(d);
    os << "(DEF_loop_measures ";
    id(l->id);
    os << ' ';
    list(l->measures, [&](const LoopMeasure &measure) {
      os << (measure.loop == LoopKind::While ? "(while " : "(until ");
      exp(measure.exp);
      os << ')';
    });
    break;
  }
  case K::Register: {
    auto *r = cast<RegisterDef>(d);
    os << "(DEF_register ";
    type(r->type);
    os << ' ';
    id(r->id);
    os << ' ';
    optionalExp(r->init);
    annot(r->regAnnot);
    break;
  }
  case K::InternalMutrec:
    os << "(DEF_internal_mutrec ";
    list(cast<InternalMutrecDef>(d)->funDefs,
         [&](const FunDef *fun) { funDef(fun); });
    break;
  case K::Pragma: {
    auto *p = cast<PragmaDef>(d);
    os << "(DEF_pragma ";
    string(p->name);
    os << ' ';
    if (p->isStructured) {
      os << "(structured ";
      list(p->fields, [&](const AttrField &field) {
        os << '(';
        string(field.key);
        os << ' ';
        attrData(*field.value);
        os << ')';
      });
    } else {
      os << "(line ";
      string(p->line);
    }
    os << ')';
    break;
  }
  }
  os << ')';
}

void Printer::print() {
  os << "sail-ast " << serializationVersion << ' ';
  string(program.getSailVersion());
  os << '\n';
  for (const Def *d : program.getDefs()) {
    def(d);
    os << '\n';
  }
}

} // namespace

void isakit::sail::printDump(llvm::raw_ostream &os, const Program &program) {
  Printer(os, program).print();
}
