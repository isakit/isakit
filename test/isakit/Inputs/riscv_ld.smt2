; LD writes no register other than rd.
(declare-const i (_ BitVec 5))
(assert (distinct i ((_ extract 11 7) enc0)))
(assert (not (= (s1.reg i) (s0.reg i))))
(check-sat)
