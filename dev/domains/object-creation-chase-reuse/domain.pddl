;; Chase view of the delete relaxation (dev/oc-chase-notes.md), tests 5 and
;; 7: restricted-chase blocking. A truck is bought at the headquarters; when
;; a truck with space already is there (at no greater cost than buying), the
;; relaxation does not create a Skolem truck.
(define (domain chase-reuse)
  (:requirements :strips :typing :action-costs)
  (:types loc truck pkg)
  (:predicates
    (HQ ?l - loc)
    (ROAD ?a ?b - loc)
    (at ?t - truck ?l - loc)
    (has-space ?t - truck)
    (pkg-at ?p - pkg ?l - loc)
    (in ?p - pkg ?t - truck))
  (:functions (total-cost))

  (:action buy-truck
    :parameters (?l - loc)
    :precondition (HQ ?l)
    :effect (and
      (:new (?t - truck) (and (at ?t ?l) (has-space ?t)))
      (increase (total-cost) 2)))

  (:action drive
    :parameters (?t - truck ?a ?b - loc)
    :precondition (and (at ?t ?a) (ROAD ?a ?b))
    :effect (and (not (at ?t ?a)) (at ?t ?b) (increase (total-cost) 1)))

  (:action load
    :parameters (?p - pkg ?t - truck ?l - loc)
    :precondition (and (at ?t ?l) (pkg-at ?p ?l) (has-space ?t))
    :effect (and (not (pkg-at ?p ?l)) (not (has-space ?t)) (in ?p ?t)
                 (increase (total-cost) 1)))

  (:action unload
    :parameters (?p - pkg ?t - truck ?l - loc)
    :precondition (and (at ?t ?l) (in ?p ?t))
    :effect (and (not (in ?p ?t)) (pkg-at ?p ?l) (has-space ?t)
                 (increase (total-cost) 1))))
