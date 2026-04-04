// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_case
asl.func @test_case(%s : !asl.enum<"AccType">) {
  // CHECK: asl.case %arg0 : !asl.enum<"AccType">
  asl.case %s : !asl.enum<"AccType"> {
    // CHECK: asl.when ["AccType_NORMAL"]
    asl.when ["AccType_NORMAL"] {
      asl.yield
    }
    // CHECK: asl.when ["AccType_VEC", "AccType_STREAM"]
    asl.when ["AccType_VEC", "AccType_STREAM"] {
      asl.yield
    }
    // CHECK: asl.otherwise
    asl.otherwise {
      asl.yield
    }
    asl.yield
  }
  asl.return
}

// CHECK-LABEL: asl.func @test_case_with_guard
asl.func @test_case_with_guard(%s : !asl.enum<"AccType">, %cond : i1) {
  asl.case %s : !asl.enum<"AccType"> {
    asl.when ["AccType_NORMAL"] {
      // CHECK: asl.guard %arg1
      asl.guard %cond
      asl.yield
    }
    asl.otherwise {
      asl.yield
    }
    asl.yield
  }
  asl.return
}
