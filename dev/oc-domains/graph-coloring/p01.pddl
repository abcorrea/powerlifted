;; generate.py graph-coloring --seed 1014 --vertices 5 --density 0.4 --precolored 0
(define (problem graph-coloring-p01)
  (:domain graph-coloring)
  (:objects
    v1 v2 v3 v4 v5 - vertex
  )
  (:init
    (= (total-cost) 0)
    (EDGE v1 v3)
    (EDGE v3 v1)
    (EDGE v1 v4)
    (EDGE v4 v1)
    (EDGE v3 v5)
    (EDGE v5 v3)
  )
  (:goal (forall (?v - vertex) (painted ?v)))
  (:metric minimize (total-cost))
)
