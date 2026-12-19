; MOV r64, m64 with the trap flag clear writes no general register but the
; one of ModRM.reg.
(define-fun dst () (_ BitVec 5) (concat #b0 ((_ extract 2 2) enc0) ((_ extract 21 19) enc0)))
(declare-const i (_ BitVec 5))
(assert (= ((_ extract 8 8) s0.RFLAGS) #b0))
(assert (not (or (= i dst) (= (select s1.GPR i) (select s0.GPR i)))))
(check-sat)
