; The second step keeps the state that the first leaves, and some state
; satisfies the relation.
(assert (= enc0 #x01000000))
(assert (= enc1 #x01000000))
(push 1)
(assert (not (and (= s2.A s1.A) (= s1.A (bvadd s0.A #x0000000000000001)))))
(check-sat)
(pop 1)
(check-sat)
