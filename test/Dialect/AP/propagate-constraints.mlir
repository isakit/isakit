// RUN: %sl-opt --ap-propagate-constraints --canonicalize %s | FileCheck %s

// Addition: [0, 255] + [0, 255] -> [0, 510].
// CHECK-LABEL: func.func @addi
// CHECK-DAG: %[[C0:.*]] = ap.constant 0
// CHECK-DAG: %[[C510:.*]] = ap.constant 510
// CHECK: ap.addi
// CHECK: ap.constrain %{{.*}}, [%[[C0]], %[[C510]]] : !ap.int
func.func @addi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  %sum = ap.addi %ac, %bc : !ap.int
  return %sum : !ap.int
}

// Subtraction: [0, 10] - [0, 5] -> [-5, 10].
// CHECK-LABEL: func.func @subi
// CHECK-DAG: %[[LO:.*]] = ap.constant -5
// CHECK-DAG: %[[HI:.*]] = ap.constant 10
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @subi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %c5 = ap.constant 5 : !ap.int
  %ac = ap.constrain %a, [%c0, %c10] : !ap.int
  %bc = ap.constrain %b, [%c0, %c5] : !ap.int
  %diff = ap.subi %ac, %bc : !ap.int
  return %diff : !ap.int
}

// Negation: negi([0, 255]) -> [-255, 0].
// CHECK-LABEL: func.func @negi
// CHECK-DAG: %[[LO:.*]] = ap.constant -255
// CHECK-DAG: %[[HI:.*]] = ap.constant 0
// CHECK: ap.negi
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @negi(%a: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %neg = ap.negi %ac : !ap.int
  return %neg : !ap.int
}

// Absolute value: absi([-10, 5]) -> [0, 10].
// CHECK-LABEL: func.func @absi
// CHECK-DAG: %[[LO:.*]] = ap.constant 0
// CHECK-DAG: %[[HI:.*]] = ap.constant 10
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @absi(%a: !ap.int) -> !ap.int {
  %cn10 = ap.constant -10 : !ap.int
  %c5 = ap.constant 5 : !ap.int
  %ac = ap.constrain %a, [%cn10, %c5] : !ap.int
  %abs = ap.absi %ac : !ap.int
  return %abs : !ap.int
}

// extsi(i8) -> [-128, 127].
// CHECK-LABEL: func.func @extsi
// CHECK-DAG: %[[LO:.*]] = ap.constant -128
// CHECK-DAG: %[[HI:.*]] = ap.constant 127
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @extsi(%x: i8) -> !ap.int {
  %e = ap.extsi %x : i8 -> !ap.int
  return %e : !ap.int
}

// extui(i8) -> [0, 255].
// CHECK-LABEL: func.func @extui
// CHECK-DAG: %[[LO:.*]] = ap.constant 0
// CHECK-DAG: %[[HI:.*]] = ap.constant 255
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @extui(%x: i8) -> !ap.int {
  %e = ap.extui %x : i8 -> !ap.int
  return %e : !ap.int
}

// Chained: addi([0,10], [0,10]) -> [0,20], then negi -> [-20, 0].
// CHECK-LABEL: func.func @chain
// CHECK-DAG: %[[LO:.*]] = ap.constant -20
// CHECK-DAG: %[[HI:.*]] = ap.constant 0
// CHECK: ap.negi
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @chain(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %ac = ap.constrain %a, [%c0, %c10] : !ap.int
  %bc = ap.constrain %b, [%c0, %c10] : !ap.int
  %sum = ap.addi %ac, %bc : !ap.int
  %neg = ap.negi %sum : !ap.int
  return %neg : !ap.int
}

// Mini: mini([0, 10], [5, 20]) -> [0, 10].
// CHECK-LABEL: func.func @mini
// CHECK-DAG: %[[LO:.*]] = ap.constant 0
// CHECK-DAG: %[[HI:.*]] = ap.constant 10
// CHECK: ap.mini
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @mini(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c5 = ap.constant 5 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %c20 = ap.constant 20 : !ap.int
  %ac = ap.constrain %a, [%c0, %c10] : !ap.int
  %bc = ap.constrain %b, [%c5, %c20] : !ap.int
  %m = ap.mini %ac, %bc : !ap.int
  return %m : !ap.int
}

// No propagation: unconstrained input.
// CHECK-LABEL: func.func @unconstrained
// CHECK: ap.addi
// CHECK-NOT: ap.constrain
func.func @unconstrained(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %sum = ap.addi %a, %b : !ap.int
  return %sum : !ap.int
}

// No propagation: only one input constrained.
// CHECK-LABEL: func.func @partial
// CHECK: ap.addi
// CHECK-NOT: ap.constrain %{{.*}}, [
func.func @partial(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %ac = ap.constrain %a, [%c0, %c10] : !ap.int
  %sum = ap.addi %ac, %b : !ap.int
  return %sum : !ap.int
}

// Modulo: modi(_, [1, 10]) -> [0, 9].
// CHECK-LABEL: func.func @modi
// CHECK-DAG: %[[LO:.*]] = ap.constant 0
// CHECK-DAG: %[[HI:.*]] = ap.constant 9
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @modi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c1 = ap.constant 1 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %bc = ap.constrain %b, [%c1, %c10] : !ap.int
  %m = ap.modi %a, %bc : !ap.int
  return %m : !ap.int
}
