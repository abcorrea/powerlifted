;; The only truck is five moves away from the headquarters; buying costs 2.
;; Optimal: buy, load, drive, unload = 5. In the initial state the bought
;; truck is not blocked (the existing one reaches hq at cost 5 > 2), but it
;; is with p2-create-penalty=100 (5 <= 102).
(define (problem chase-reuse-02)
  (:domain chase-reuse)
  (:objects hq l1 f1 f2 f3 f4 f5 - loc t0 - truck p - pkg)
  (:init
    (HQ hq) (ROAD hq l1) (ROAD l1 hq)
    (ROAD f5 f4) (ROAD f4 f3) (ROAD f3 f2) (ROAD f2 f1) (ROAD f1 hq)
    (at t0 f5) (has-space t0) (pkg-at p hq)
    (= (total-cost) 0))
  (:goal (pkg-at p l1))
  (:metric minimize (total-cost)))
