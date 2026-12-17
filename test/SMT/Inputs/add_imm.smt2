; With sf set, sh clear, and Rd and Rn not 31, ADD (immediate) retires with
; R[d] equal to R[n] plus the immediate.
(assert (= ((_ extract 31 31) enc0) #b1))
(assert (= ((_ extract 22 22) enc0) #b0))
(assert (distinct ((_ extract 4 0) enc0) #b11111))
(assert (distinct ((_ extract 9 5) enc0) #b11111))
(assert (not (and (= outcome1 Outcome.Retired)
                  (= (select s1.R ((_ extract 4 0) enc0))
                     (bvadd (select s0.R ((_ extract 9 5) enc0))
                            ((_ zero_extend 52) ((_ extract 21 10) enc0)))))))
(check-sat)
