;; generate.py cutting-stock --seed 3013 --orders 4 --max_len 6 --stock 1
(define (problem cutting-stock-p03)
  (:domain cutting-stock)
  (:objects
    l1 l2 l3 l4 l5 l6 - len
    o1 o2 o3 o4 - order
  )
  (:init
    (= (total-cost) 0)
    (SUM l1 l1 l2)
    (SUM l1 l2 l3)
    (SUM l1 l3 l4)
    (SUM l1 l4 l5)
    (SUM l1 l5 l6)
    (SUM l2 l2 l4)
    (SUM l2 l3 l5)
    (SUM l2 l4 l6)
    (SUM l3 l3 l6)
    (STOCK-LENGTH l6)
    (wants o1 l4)
    (wants o2 l1)
    (wants o3 l1)
    (wants o4 l2)
  )
  (:goal (and (fulfilled o1) (fulfilled o2) (fulfilled o3) (fulfilled o4)))
  (:metric minimize (total-cost))
)
