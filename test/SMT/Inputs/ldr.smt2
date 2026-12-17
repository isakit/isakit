; LDR (immediate) writes no register other than Rt.
(declare-const i (_ BitVec 5))
(assert (distinct i ((_ extract 4 0) enc0)))
(assert (not (= (select s1.R i) (select s0.R i))))
(check-sat)
