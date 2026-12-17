; With sf set and Rd and Rm not 31, UDIV by zero retires with R[d] equal to
; zero.
(assert (= ((_ extract 31 31) enc0) #b1))
(assert (distinct ((_ extract 4 0) enc0) #b11111))
(assert (distinct ((_ extract 20 16) enc0) #b11111))
(assert (= (select s0.R ((_ extract 20 16) enc0)) #x0000000000000000))
(assert (not (and (= outcome1 Outcome.Retired)
                  (= (select s1.R ((_ extract 4 0) enc0)) #x0000000000000000))))
(check-sat)
