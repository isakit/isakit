// RUN: c++ -std=c++17 -I %S/../../include -o %t/constraint-domain %s -lstdc++
// RUN: %t/constraint-domain

// Unit tests for constraint domain operations (TypeAlgebra Phase 1).

#include "aslkit/Sema/TypeInfo.h"

// Pull in the implementation directly since we can't link against the library
// easily in a lit test. This is a self-contained unit test.
#include "../../lib/Sema/Polynomial.cpp"
#include "../../lib/Sema/TypeAlgebra.cpp"
#include "../../lib/Sema/Env.cpp"

#include <cassert>
#include <cstdio>

using namespace aslkit;

//===----------------------------------------------------------------------===//
// Helpers
//===----------------------------------------------------------------------===//

static void assertEq(const std::vector<IntConstraint> &cs,
                     std::initializer_list<std::pair<int64_t, int64_t>> expected) {
  auto it = expected.begin();
  assert(cs.size() == expected.size());
  for (size_t i = 0; i < cs.size(); i++, it++) {
    assert(cs[i].lo == it->first);
    assert(cs[i].hi == it->second);
  }
}

//===----------------------------------------------------------------------===//
// normalizeConstraints
//===----------------------------------------------------------------------===//

static void testNormalize() {
  // Empty input.
  assertEq(normalizeConstraints({}), {});

  // Single exact.
  assertEq(normalizeConstraints({IntConstraint::exact(5)}), {{5, 5}});

  // Overlapping ranges merge.
  assertEq(normalizeConstraints({{1, 5}, {3, 8}}), {{1, 8}});

  // Adjacent ranges merge.
  assertEq(normalizeConstraints({{1, 3}, {4, 6}}), {{1, 6}});

  // Non-overlapping stay separate.
  assertEq(normalizeConstraints({{1, 3}, {5, 7}}), {{1, 3}, {5, 7}});

  // Unsorted input gets sorted.
  assertEq(normalizeConstraints({{10, 20}, {1, 5}}), {{1, 5}, {10, 20}});

  // Empty intervals (lo > hi) are removed.
  assertEq(normalizeConstraints({{5, 3}, {1, 2}}), {{1, 2}});

  // Multiple overlapping merge into one.
  assertEq(normalizeConstraints({{1, 3}, {2, 5}, {4, 8}}), {{1, 8}});

  // Exact values adjacent to ranges.
  assertEq(normalizeConstraints({IntConstraint::exact(3),
                                 IntConstraint::exact(4),
                                 IntConstraint::exact(5)}),
           {{3, 5}});

  printf("  normalizeConstraints: OK\n");
}

//===----------------------------------------------------------------------===//
// constraintSubset
//===----------------------------------------------------------------------===//

static void testSubset() {
  // Empty is subset of anything.
  assert(constraintSubset({}, {{1, 10}}));
  assert(constraintSubset({}, {}));

  // Non-empty is not subset of empty.
  assert(!constraintSubset({{1, 5}}, {}));

  // Exact value in range.
  assert(constraintSubset({{3, 3}}, {{1, 10}}));

  // Exact value not in range.
  assert(!constraintSubset({{11, 11}}, {{1, 10}}));

  // Subrange.
  assert(constraintSubset({{2, 5}}, {{1, 10}}));

  // Equal ranges.
  assert(constraintSubset({{1, 10}}, {{1, 10}}));

  // Wider range not subset of narrower.
  assert(!constraintSubset({{1, 10}}, {{2, 5}}));

  // Multiple intervals, both subsets.
  assert(constraintSubset({{1, 3}, {7, 9}}, {{0, 10}}));

  // Multiple intervals, one not contained.
  assert(!constraintSubset({{1, 3}, {12, 15}}, {{0, 10}}));

  // {2,4} subset of {0..8}.
  assert(constraintSubset({{2, 2}, {4, 4}}, {{0, 8}}));

  // {2,4} not subset of {1,3}.
  assert(!constraintSubset({{2, 2}, {4, 4}}, {{1, 1}, {3, 3}}));

  printf("  constraintSubset: OK\n");
}

//===----------------------------------------------------------------------===//
// constraintUnion / constraintIntersect
//===----------------------------------------------------------------------===//

static void testUnionIntersect() {
  // Union of disjoint.
  assertEq(constraintUnion({{1, 3}}, {{5, 7}}), {{1, 3}, {5, 7}});

  // Union of overlapping.
  assertEq(constraintUnion({{1, 5}}, {{3, 7}}), {{1, 7}});

  // Union of adjacent.
  assertEq(constraintUnion({{1, 3}}, {{4, 6}}), {{1, 6}});

  // Intersection of overlapping.
  assertEq(constraintIntersect({{1, 5}}, {{3, 7}}), {{3, 5}});

  // Intersection of disjoint.
  assertEq(constraintIntersect({{1, 3}}, {{5, 7}}), {});

  // Intersection of contained.
  assertEq(constraintIntersect({{1, 10}}, {{3, 7}}), {{3, 7}});

  // Intersection with multiple intervals.
  assertEq(constraintIntersect({{1, 5}, {8, 12}}, {{3, 10}}),
           {{3, 5}, {8, 10}});

  printf("  constraintUnion/Intersect: OK\n");
}

//===----------------------------------------------------------------------===//
// constraintBinop
//===----------------------------------------------------------------------===//

static void testBinop() {
  // ADD: {2,4} + {1..5} = {3..9}
  auto r = constraintBinop(BinaryOp::Add,
                           {{2, 2}, {4, 4}},
                           {{1, 5}});
  assert(constraintSubset({{3, 3}}, r));  // 2+1
  assert(constraintSubset({{9, 9}}, r));  // 4+5
  assert(constraintSubset({{3, 9}}, r));

  // ADD: exact + exact.
  assertEq(constraintBinop(BinaryOp::Add, {{3, 3}}, {{7, 7}}), {{10, 10}});

  // SUB: {10} - {3} = {7}.
  assertEq(constraintBinop(BinaryOp::Sub, {{10, 10}}, {{3, 3}}), {{7, 7}});

  // SUB: {5..10} - {1..3} = {2..9}.
  r = constraintBinop(BinaryOp::Sub, {{5, 10}}, {{1, 3}});
  assert(constraintSubset({{2, 9}}, r));

  // MUL: {2} * {3} = {6}.
  assertEq(constraintBinop(BinaryOp::Mul, {{2, 2}}, {{3, 3}}), {{6, 6}});

  // MUL: {1..3} * {2} = {2..6}.
  r = constraintBinop(BinaryOp::Mul, {{1, 3}}, {{2, 2}});
  assert(constraintSubset({{2, 6}}, r));

  // MOD: anything MOD {8} = {0..7}.
  r = constraintBinop(BinaryOp::Mod, {{0, 100}}, {{8, 8}});
  assert(constraintSubset({{0, 7}}, r));

  // EXP: {2} ^ {3} = {8}.
  assertEq(constraintBinop(BinaryOp::Exp, {{2, 2}}, {{3, 3}}), {{8, 8}});

  // EXP: {2} ^ {0..3} = {1..8} (2^0=1, 2^1=2, 2^2=4, 2^3=8).
  r = constraintBinop(BinaryOp::Exp, {{2, 2}}, {{0, 3}});
  assert(constraintSubset({{1, 1}}, r));
  assert(constraintSubset({{8, 8}}, r));

  // SHL: {1} << {3} = {8}.
  assertEq(constraintBinop(BinaryOp::Shl, {{1, 1}}, {{3, 3}}), {{8, 8}});

  // SHR: {16} >> {2} = {4}.
  assertEq(constraintBinop(BinaryOp::Shr, {{16, 16}}, {{2, 2}}), {{4, 4}});

  // Empty operands produce empty result.
  assertEq(constraintBinop(BinaryOp::Add, {}, {{1, 5}}), {});
  assertEq(constraintBinop(BinaryOp::Add, {{1, 5}}, {}), {});

  printf("  constraintBinop: OK\n");
}

//===----------------------------------------------------------------------===//
// Type relation operations
//===----------------------------------------------------------------------===//

static void testTypeRelations() {
  Env env;

  // Integer equality.
  assert(typeEqual(env, TyInfo::makeInteger(), TyInfo::makeInteger()));

  // Constrained integer equality.
  auto ci1 = TyInfo::makeConstrainedInteger({{2, 2}, {4, 4}});
  auto ci2 = TyInfo::makeConstrainedInteger({{2, 2}, {4, 4}});
  auto ci3 = TyInfo::makeConstrainedInteger({{1, 5}});
  assert(typeEqual(env, ci1, ci2));
  assert(!typeEqual(env, ci1, ci3));

  // Bits equality.
  assert(typeEqual(env, TyInfo::makeBits(32), TyInfo::makeBits(32)));
  assert(!typeEqual(env, TyInfo::makeBits(32), TyInfo::makeBits(64)));

  // Bit == Bits(1).
  assert(typeEqual(env, TyInfo::makeBit(), TyInfo::makeBits(1)));

  // Boolean/Real/String self-equality.
  assert(typeEqual(env, TyInfo::makeBoolean(), TyInfo::makeBoolean()));
  assert(typeEqual(env, TyInfo::makeReal(), TyInfo::makeReal()));
  assert(typeEqual(env, TyInfo::makeString(), TyInfo::makeString()));

  // Different kinds not equal.
  assert(!typeEqual(env, TyInfo::makeInteger(), TyInfo::makeBoolean()));
  assert(!typeEqual(env, TyInfo::makeBits(32), TyInfo::makeInteger()));

  // Tuple equality.
  auto t1 = TyInfo::makeTuple({TyInfo::makeInteger(), TyInfo::makeBoolean()});
  auto t2 = TyInfo::makeTuple({TyInfo::makeInteger(), TyInfo::makeBoolean()});
  auto t3 = TyInfo::makeTuple({TyInfo::makeBoolean(), TyInfo::makeInteger()});
  assert(typeEqual(env, t1, t2));
  assert(!typeEqual(env, t1, t3));

  printf("  typeEqual: OK\n");

  // subtypeSatisfies: unconstrained integer accepts everything.
  assert(subtypeSatisfies(env, ci1, TyInfo::makeInteger()));

  // subtypeSatisfies: constrained subset.
  assert(subtypeSatisfies(env, ci1, ci3));  // {2,4} subset of {1..5}
  assert(!subtypeSatisfies(env, ci3, ci1)); // {1..5} not subset of {2,4}

  // subtypeSatisfies: same bitvector width.
  assert(subtypeSatisfies(env, TyInfo::makeBits(32), TyInfo::makeBits(32)));
  assert(!subtypeSatisfies(env, TyInfo::makeBits(32), TyInfo::makeBits(64)));

  // subtypeSatisfies: Bit and Bits(1).
  assert(subtypeSatisfies(env, TyInfo::makeBit(), TyInfo::makeBits(1)));
  assert(subtypeSatisfies(env, TyInfo::makeBits(1), TyInfo::makeBit()));

  printf("  subtypeSatisfies: OK\n");

  // typeSatisfies with named types and subtype hierarchy.
  env.addType("Animal", TyInfo::makeInteger());
  env.addType("Dog", TyInfo::makeInteger());
  env.addSubtype("Dog", "Animal");

  assert(env.isSubtypeOf("Dog", "Animal"));
  assert(!env.isSubtypeOf("Animal", "Dog"));

  auto dog = TyInfo::makeNamed("Dog");
  auto animal = TyInfo::makeNamed("Animal");
  assert(typeSatisfies(env, dog, animal));
  assert(!typeSatisfies(env, animal, dog));

  // Same named type satisfies itself.
  assert(typeSatisfies(env, dog, dog));

  printf("  typeSatisfies: OK\n");
}

//===----------------------------------------------------------------------===//
// Lowest common ancestor
//===----------------------------------------------------------------------===//

static void testLCA() {
  Env env;

  // Same type -> itself.
  auto lca1 = lowestCommonAncestor(env, TyInfo::makeInteger(),
                                    TyInfo::makeInteger());
  assert(lca1.has_value());
  assert(lca1->isInteger());

  // Constrained integers -> union of constraints.
  auto a = TyInfo::makeConstrainedInteger({{1, 3}});
  auto b = TyInfo::makeConstrainedInteger({{5, 7}});
  auto lca2 = lowestCommonAncestor(env, a, b);
  assert(lca2.has_value());
  assert(lca2->constraintKind == ConstraintKind::WellConstrained);
  // Union: {1..3, 5..7}.
  assert(lca2->constraints.size() == 2);
  assert(lca2->constraints[0].lo == 1 && lca2->constraints[0].hi == 3);
  assert(lca2->constraints[1].lo == 5 && lca2->constraints[1].hi == 7);

  // One unconstrained -> unconstrained.
  auto lca3 = lowestCommonAncestor(env, a, TyInfo::makeInteger());
  assert(lca3.has_value());
  assert(lca3->isUnconstrained());

  // Same bitvector width.
  auto lca4 = lowestCommonAncestor(env, TyInfo::makeBits(32),
                                    TyInfo::makeBits(32));
  assert(lca4.has_value());
  assert(lca4->isBits() && lca4->width == 32);

  // Different bitvector widths -> no LCA.
  auto lca5 = lowestCommonAncestor(env, TyInfo::makeBits(32),
                                    TyInfo::makeBits(64));
  assert(!lca5.has_value());

  // Different kinds -> no LCA.
  auto lca6 = lowestCommonAncestor(env, TyInfo::makeInteger(),
                                    TyInfo::makeBoolean());
  assert(!lca6.has_value());

  // Tuple LCA (element-wise).
  auto t1 = TyInfo::makeTuple(
      {TyInfo::makeConstrainedInteger({{1, 3}}), TyInfo::makeBoolean()});
  auto t2 = TyInfo::makeTuple(
      {TyInfo::makeConstrainedInteger({{5, 7}}), TyInfo::makeBoolean()});
  auto lca7 = lowestCommonAncestor(env, t1, t2);
  assert(lca7.has_value());
  assert(lca7->kind == TyKind::Tuple);
  assert(lca7->elements.size() == 2);
  assert(lca7->elements[0].constraintKind == ConstraintKind::WellConstrained);
  assert(lca7->elements[1].isBoolean());

  // Named type LCA with subtype hierarchy.
  env.addType("Base", TyInfo::makeInteger());
  env.addType("Sub1", TyInfo::makeInteger());
  env.addType("Sub2", TyInfo::makeInteger());
  env.addSubtype("Sub1", "Base");
  env.addSubtype("Sub2", "Base");

  auto lca8 = lowestCommonAncestor(env, TyInfo::makeNamed("Sub1"),
                                    TyInfo::makeNamed("Sub2"));
  assert(lca8.has_value());
  assert(lca8->kind == TyKind::Named && lca8->name == "Base");

  printf("  lowestCommonAncestor: OK\n");
}

//===----------------------------------------------------------------------===//
// Main
//===----------------------------------------------------------------------===//

int main() {
  printf("Constraint domain tests:\n");
  testNormalize();
  testSubset();
  testUnionIntersect();
  testBinop();

  printf("\nType relation tests:\n");
  testTypeRelations();
  testLCA();

  printf("\nAll tests passed.\n");
  return 0;
}
