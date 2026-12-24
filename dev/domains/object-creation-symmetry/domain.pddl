;; Couriers are hired (created) at the depot and are interchangeable, so the
;; states reached by hiring and moving them in different orders are equal up
;; to a renaming of the created objects. Used to test the duplicate detection
;; modulo that renaming (--param sym-canonical=1).
(define (domain courier-company)
  (:requirements :strips :typing)
  (:types place parcel courier)
  (:predicates
    (parcel-at ?p - parcel ?l - place)
    (courier-at ?c - courier ?l - place)
    (carries ?c - courier ?p - parcel)
    (free ?c - courier)
    (road ?a ?b - place)
    (depot ?l - place))

  (:action hire
    :parameters (?l - place)
    :precondition (depot ?l)
    :effect (:new (?c - courier) (and (courier-at ?c ?l) (free ?c))))

  (:action walk
    :parameters (?c - courier ?a ?b - place)
    :precondition (and (courier-at ?c ?a) (road ?a ?b))
    :effect (and (not (courier-at ?c ?a)) (courier-at ?c ?b)))

  (:action take
    :parameters (?c - courier ?p - parcel ?l - place)
    :precondition (and (courier-at ?c ?l) (parcel-at ?p ?l) (free ?c))
    :effect (and (not (parcel-at ?p ?l)) (not (free ?c)) (carries ?c ?p)))

  (:action give
    :parameters (?c - courier ?p - parcel ?l - place)
    :precondition (and (courier-at ?c ?l) (carries ?c ?p))
    :effect (and (not (carries ?c ?p)) (parcel-at ?p ?l) (free ?c))))
