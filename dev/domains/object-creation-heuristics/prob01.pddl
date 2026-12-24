;; Two depots (a and e) on a line a-b-c-d-e. Parcel x goes from b to c and
;; parcel y from d to a. Optimal: hire one courier at a (3), walk to b,
;; take x, walk to c, give x, walk to d, take y, walk back d-c-b-a, give y:
;; 3 + 1 + 1 + 1 + 1 + 1 + 1 + 3 + 1 = 13.
(define (problem courier-hiring-01)
  (:domain courier-hiring)
  (:objects a b c d e - place x y - parcel)
  (:init
    (depot a) (depot e)
    (road a b) (road b a) (road b c) (road c b)
    (road c d) (road d c) (road d e) (road e d)
    (parcel-at x b) (parcel-at y d)
    (= (total-cost) 0))
  (:goal (and (parcel-at x c) (parcel-at y a)))
  (:metric minimize (total-cost)))
