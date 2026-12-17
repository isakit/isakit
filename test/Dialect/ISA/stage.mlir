// RUN: isakit-opt %s --split-input-file --verify-diagnostics | FileCheck %s

// CHECK: module attributes {isa.stage = "dynamic"}
module attributes {isa.stage = "dynamic"} {
}

// -----

// CHECK: module attributes {isa.stage = "static"}
module attributes {isa.stage = "static"} {
}

// -----

// expected-error @+1 {{requires 'isa.stage' to be "dynamic" or "static"}}
module attributes {isa.stage = "partial"} {
}

// -----

// expected-error @+1 {{requires 'isa.stage' to be "dynamic" or "static"}}
module attributes {isa.stage = 1 : i32} {
}

// -----

// expected-error @+1 {{has 'isa.stage', which only a module may have}}
func.func @f() attributes {isa.stage = "static"} {
  return
}
