;; generate.py cutting-stock --seed 1013 --orders 2 --max_len 5 --stock 1
(define (problem cutting-stock-p01)
  (:domain cutting-stock)
  (:objects
    l1 l2 l3 l4 l5 - len
    o1 o2 - order
  )
  (:init
    (= (total-cost) 0)
    (SUM l1 l1 l2)
    (SUM l1 l2 l3)
    (SUM l1 l3 l4)
    (SUM l1 l4 l5)
    (SUM l2 l2 l4)
    (SUM l2 l3 l5)
    (STOCK-LENGTH l5)
    (wants o1 l4)
    (wants o2 l3)
  )
  (:goal (and (fulfilled o1) (fulfilled o2)))
  (:metric minimize (total-cost))
)
