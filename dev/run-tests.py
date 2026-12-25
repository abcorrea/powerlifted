#! /usr/bin/env python3
# -*- coding: utf-8 -*-

import argparse
import json
import os
import subprocess
import sys
import timeit
from dataclasses import dataclass
from typing import Optional

from itertools import product
from pathlib import Path

"""
This test component checks that plans found in several different domains
and configurations have the expected optimal cost, and optionally tracks
performance metrics (wall time, peak memory) per test.

The expected run time of each run is less than 30s.
"""

BASEDIR = Path(__file__).resolve().parent.parent

# Commented instances have costs which are currently ignored
OPTIMAL_PLAN_COSTS = {'domains/airport/p05-airport2-p1.pddl': 21,
                      'domains/blocks/probBLOCKS-4-0.pddl': 6,
                      'domains/gripper/prob01.pddl': 11,
                      'domains/movie/prob30.pddl': 7,
                      'domains/openstacks/p01.pddl': 2,
                      'domains/organic-synthesis/p05.pddl': 2}
SEARCH_CONFIGS = ['bfs', 'gbfs']
HEURISTIC_CONFIGS = ['blind']
GENERATOR_CONFIGS = ['full_reducer', 'join', 'yannakakis']

SPECIAL_PLAN_TESTS = [
    {
        'instance': 'domains/blocks/probBLOCKS-4-0.pddl',
        'label': 'probBLOCKS-4-0-clique',
        'cost': 6,
        'validate': True,
        'configs': [('bfs', 'blind', 'clique_bk'),
                    ('bfs', 'blind', 'clique_kckp')],
    },
    {
        'instance': 'domains/object-creation/prob01.pddl',
        'label': 'object-creation-prob01',
        'cost': 1,
        'validate': False,
        'configs': [('bfs', 'blind', 'full_reducer')],
    },
    {
        # Delete-relaxation heuristics with object creation: the relaxed plan
        # must hire a courier that does not exist yet. By default the
        # Skolem term of a created object depends on the creating action's
        # parameters (one courier constant per depot). h^max stays
        # admissible, so A* must return the optimal cost (13, same as
        # bfs/blind). VAL cannot parse plans with created objects (use
        # dev/oc-validate.py on the .lifted file).
        'instance': 'domains/object-creation-heuristics/prob01.pddl',
        'label': 'object-creation-heuristics-astar',
        'cost': 13,
        'validate': False,
        'required_output': ['Object creation in the delete relaxation: 1 generic Skolem '
                            'constants, Skolem term depth 1',
                            'Initial heuristic value 8'],
        'configs': [('astar', 'hmax', 'yannakakis'),
                    ('astar', 'hmax', 'full_reducer')],
    },
    {
        # Same with a single Skolem constant per creating schema.
        'instance': 'domains/object-creation-heuristics/prob01.pddl',
        'label': 'object-creation-heuristics-astar-depth0',
        'cost': 13,
        'validate': False,
        'required_output': ['Skolem term depth 0', 'Initial heuristic value 6'],
        'configs': [('astar', 'hmax', 'yannakakis')],
        'extra_args_by_config': {
            ('astar', 'hmax', 'yannakakis'): ['--param', 'w1_skolem_depth=0'],
        },
    },
    {
        'instance': 'domains/object-creation-heuristics/prob01.pddl',
        'label': 'object-creation-heuristics-satisficing',
        'cost': None,
        'validate': False,
        'required_output': ['Object creation in the delete relaxation', 'Solution found.'],
        'configs': [('gbfs', 'add', 'yannakakis'),
                    ('gbfs', 'ff', 'yannakakis'),
                    ('gbfs', 'hmax', 'yannakakis'),
                    ('gbfs', 'rff', 'yannakakis'),
                    ('lazy', 'ff', 'yannakakis'),
                    ('lazy-po', 'ff', 'yannakakis'),
                    ('lazy-prune', 'ff', 'yannakakis')],
    },
    {
        'instance': 'domains/object-creation-heuristics/prob01.pddl',
        'label': 'object-creation-heuristics-satisficing-depth0',
        'cost': None,
        'validate': False,
        'required_output': ['Skolem term depth 0', 'Solution found.'],
        'configs': [('gbfs', 'add', 'yannakakis'),
                    ('gbfs', 'ff', 'yannakakis'),
                    ('gbfs', 'rff', 'yannakakis'),
                    ('lazy-po', 'ff', 'yannakakis'),
                    ('lazy-prune', 'ff', 'yannakakis')],
        'extra_args_by_config': {
            (s, h, 'yannakakis'): ['--param', 'w1_skolem_depth=0']
            for s, h in [('gbfs', 'add'), ('gbfs', 'ff'), ('gbfs', 'rff'),
                         ('lazy-po', 'ff'), ('lazy-prune', 'ff')]
        },
    },
    {
        # BFWS engines with a relevant-atom counter / preferred operators on
        # a task with object creation: Skolem positions of the useful atoms
        # are matched by created objects, and the novelty is the
        # created-object abstraction (nov-oc). Every plan is replayed.
        'instance': 'domains/object-creation-heuristics/prob01.pddl',
        'label': 'object-creation-p1-bfws-engines',
        'cost': None,
        'validate': False,
        'required_output': ['Solution found.', 'Plan validation: OK'],
        'configs': [('bfws1-rx', 'goalcount', 'yannakakis'),
                    ('bfws2-rx', 'goalcount', 'yannakakis'),
                    ('dq-bfws1-rx', 'ff', 'yannakakis'),
                    ('dq-bfws2-rx', 'ff', 'yannakakis'),
                    ('alt-bfws1', 'ff', 'yannakakis'),
                    ('alt-bfws2', 'add', 'yannakakis'),
                    ('p1-portfolio', 'ff', 'yannakakis')],
        'extra_args_by_config': {
            (s, h, 'yannakakis'): ['--param', 'nov-oc=skip', '--param', 'nov-oc-tiebreak=sig',
                                   '--param', 'nov-oc-sig-atoms=single',
                                   '--param', 'sym-validate=1']
            for s, h in [('bfws1-rx', 'goalcount'), ('bfws2-rx', 'goalcount'),
                         ('dq-bfws1-rx', 'ff'), ('dq-bfws2-rx', 'ff'),
                         ('alt-bfws1', 'ff'), ('alt-bfws2', 'add'), ('p1-portfolio', 'ff')]
        },
    },
    {
        # BFWS with a delete-relaxation heuristic in the open-list key and
        # the novelty partition, preferred operators in a second queue.
        'instance': 'domains/object-creation-heuristics/prob01.pddl',
        'label': 'object-creation-p1-bfws-heuristic-key',
        'cost': None,
        'validate': False,
        'required_output': ['BFWS with heuristic ff: key=w,p,h,g partition=gc+h',
                            'Solution found.', 'Plan validation: OK'],
        'configs': [('bfws2', 'ff', 'yannakakis')],
        'extra_args_by_config': {
            ('bfws2', 'ff', 'yannakakis'): [
                '--param', 'nov-oc=skip', '--param', 'nov-oc-tiebreak=sig',
                '--param', 'p1-key=w,p,h,g', '--param', 'p1-part=gc+h', '--param', 'p1-dq=1',
                '--param', 'sym-validate=1'],
        },
    },
    {
        # The same key options on a task without object creation.
        'instance': 'domains/gripper/prob01.pddl',
        'label': 'gripper-p1-bfws-heuristic-key',
        'cost': None,
        'validate': False,
        'required_output': ['BFWS with heuristic ff: key=w,h,g', 'Solution found.'],
        'configs': [('bfws1', 'ff', 'yannakakis')],
        'extra_args_by_config': {
            ('bfws1', 'ff', 'yannakakis'): ['--param', 'p1-key=w,h,g', '--param', 'p1-h-eval=eager'],
        },
    },
    {
        # Axioms, object creation and the Datalog heuristics together.
        'instance': 'domains/axioms-object-creation/prob01.pddl',
        'label': 'axioms-object-creation-01-heuristics',
        'cost': 3,
        'validate': False,
        'configs': [('gbfs', 'ff', 'yannakakis'),
                    ('gbfs', 'add', 'yannakakis'),
                    ('astar', 'hmax', 'yannakakis')],
    },
    {
        # Regression test for issue #64: disjunctive preconditions are split
        # into several action schemas with the same name, and the Datalog
        # heuristics used to collapse them into a single action predicate.
        'instance': 'domains/disjunction/prob01.pddl',
        'label': 'disjunction-prob01',
        'cost': 2,
        'validate': True,
        'configs': [('gbfs', 'add', 'full_reducer'),
                    ('gbfs', 'hmax', 'full_reducer'),
                    ('gbfs', 'ff', 'full_reducer'),
                    ('gbfs', 'rff', 'full_reducer')],
    },
    {
        'instance': 'domains/blocks/probBLOCKS-4-0.pddl',
        'label': 'probBLOCKS-4-0-full-novelty',
        'cost': None,
        'validate': True,
        'required_output': ['--full-novelty-check',
                            'Total number of goal atoms:',
                            'Initial heuristic value ',
                            'Starting BFWS',
                            'Using version with R-X',
                            'Initial h-add value of the task:'],
        'configs': [('bfws1-rx', 'blind', 'full_reducer')],
        'extra_args_by_config': {
            ('bfws1-rx', 'blind', 'full_reducer'): ['--full-novelty-check'],
        },
    },
]

HEURISTIC_PLAN_TESTS = [
    {
        'instance': 'domains/blocks/probBLOCKS-4-0.pddl',
        'label': 'probBLOCKS-4-0-heuristics',
        'cost': None,
        'validate': True,
        'required_output': ['Time to evaluate initial state:', 'Initial heuristic value '],
        'configs': [('gbfs', 'goalcount', 'full_reducer'),
                    ('gbfs', 'add', 'full_reducer'),
                    ('gbfs', 'hmax', 'full_reducer'),
                    ('gbfs', 'ff', 'full_reducer'),
                    ('gbfs', 'rff', 'full_reducer')],
    },
    {
        'instance': 'domains/gripper/prob01.pddl',
        'label': 'prob01-heuristics',
        'cost': None,
        'validate': True,
        'required_output': ['Time to evaluate initial state:', 'Initial heuristic value '],
        'configs': [('gbfs', 'goalcount', 'full_reducer'),
                    ('gbfs', 'add', 'full_reducer'),
                    ('gbfs', 'hmax', 'full_reducer'),
                    ('gbfs', 'ff', 'full_reducer'),
                    ('gbfs', 'rff', 'full_reducer')],
    },
    {
        'instance': 'domains/movie/prob30.pddl',
        'label': 'prob30-heuristics',
        'cost': None,
        'validate': True,
        'required_output': ['Time to evaluate initial state:', 'Initial heuristic value '],
        'configs': [('gbfs', 'goalcount', 'full_reducer'),
                    ('gbfs', 'add', 'full_reducer'),
                    ('gbfs', 'hmax', 'full_reducer'),
                    ('gbfs', 'ff', 'full_reducer'),
                    ('gbfs', 'rff', 'full_reducer')],
    },
]

NOVELTY_PLAN_TESTS = [
    {
        'instance': 'domains/blocks/probBLOCKS-4-0.pddl',
        'label': 'probBLOCKS-4-0-novelty',
        'cost': None,
        'validate': True,
        'configs': [('bfws1', 'blind', 'full_reducer'),
                    ('bfws1-rx', 'blind', 'full_reducer'),
                    ('alt-bfws1', 'ff', 'full_reducer'),
                    ('dq-bfws1-rx', 'ff', 'full_reducer')],
        'required_output': ['Total number of goal atoms:', 'Initial heuristic value '],
        'extra_args_by_config': {
            ('bfws1-rx', 'blind', 'full_reducer'): ['--novelty-early-stop'],
        },
        'required_output_by_config': {
            ('bfws1', 'blind', 'full_reducer'): ['Starting BFWS'],
            ('bfws1-rx', 'blind', 'full_reducer'): ['Starting BFWS',
                                                    'Using version with R-X',
                                                    'Initial h-add value of the task:'],
            ('alt-bfws1', 'ff', 'full_reducer'): ['Starting AlternatedBFWS',
                                                  'Initial h-add value of the task:'],
            ('dq-bfws1-rx', 'ff', 'full_reducer'): ['Starting Dual-Queue BFWS',
                                                    'Initial h-add value of the task:'],
        },
    },
]

NEGATED_PRECONDITION_TESTS = [
    {
        # Negated fluent and static precondition atoms, enforced as
        # anti-join filters in the join-based successor generators.
        'instance': 'domains/negated-preconditions/prob01.pddl',
        'label': 'negated-preconditions-01',
        'cost': 2,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'full_reducer'),
                    ('bfs', 'blind', 'yannakakis'),
                    ('bfs', 'blind', 'ordered_join'),
                    ('gbfs', 'ff', 'full_reducer'),
                    ('gbfs', 'add', 'yannakakis')],
    },
    {
        # Negated fluent goal atom whose positive counterpart is not even
        # relaxed-reachable: the Datalog goal rule must relax it away.
        'instance': 'domains/negated-preconditions/prob03.pddl',
        'label': 'negated-preconditions-03',
        'cost': 1,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('gbfs', 'add', 'full_reducer'),
                    ('gbfs', 'ff', 'yannakakis'),
                    ('gbfs', 'hmax', 'full_reducer'),
                    ('gbfs', 'rff', 'full_reducer')],
        'required_output_by_config': {
            ('gbfs', 'add', 'full_reducer'): ['Initial heuristic value 1'],
            ('gbfs', 'ff', 'yannakakis'): ['Initial heuristic value 1'],
        },
    },
]

AXIOM_PLAN_TESTS = [
    {
        # Recursive transitive closure (reachable) with the goal being a
        # derived atom; the recursive rule has an existential body variable.
        'instance': 'domains/axioms-reachability/prob01.pddl',
        'label': 'axioms-reachability-01',
        'cost': 2,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'yannakakis'),
                    ('astar', 'blind', 'full_reducer'),
                    ('gbfs', 'goalcount', 'full_reducer')],
    },
    {
        'instance': 'domains/axioms-reachability/prob01.pddl',
        'label': 'axioms-reachability-01-heur',
        'cost': None,
        'validate': True,
        'configs': [('gbfs', 'add', 'full_reducer'),
                    ('gbfs', 'hmax', 'full_reducer'),
                    ('gbfs', 'ff', 'join'),
                    ('gbfs', 'rff', 'full_reducer'),
                    ('lazy', 'ff', 'full_reducer')],
        'required_output_by_config': {
            ('gbfs', 'add', 'full_reducer'): ['Initial heuristic value 2'],
            ('gbfs', 'hmax', 'full_reducer'): ['Initial heuristic value 1'],
            ('gbfs', 'ff', 'join'): ['Initial heuristic value 2'],
            ('gbfs', 'rff', 'full_reducer'): ['Initial heuristic value 2'],
        },
    },
    {
        # Disjunctive goal over derived atoms: the translator introduces a
        # nullary goal axiom split into several axioms with constants in
        # their bodies.
        'instance': 'domains/axioms-reachability/prob02.pddl',
        'label': 'axioms-reachability-02',
        'cost': 1,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('gbfs', 'add', 'full_reducer'),
                    ('gbfs', 'ff', 'yannakakis')],
    },
    {
        # Recursive 'above' with the derived atom in the goal.
        'instance': 'domains/axioms-above/prob01.pddl',
        'label': 'axioms-above-01',
        'cost': 2,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'yannakakis'),
                    ('astar', 'blind', 'full_reducer')],
    },
    {
        'instance': 'domains/axioms-above/prob01.pddl',
        'label': 'axioms-above-01-heur',
        'cost': None,
        'validate': True,
        'configs': [('gbfs', 'add', 'full_reducer'),
                    ('gbfs', 'hmax', 'full_reducer'),
                    ('gbfs', 'ff', 'full_reducer'),
                    ('gbfs', 'rff', 'full_reducer')],
        'required_output': ['Initial heuristic value 2'],
    },
    {
        # Recursive 'above' used in an action precondition; the initial
        # state already satisfies it through the recursive rule.
        'instance': 'domains/axioms-above/prob02.pddl',
        'label': 'axioms-above-02',
        'cost': 1,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'full_reducer'),
                    ('gbfs', 'ff', 'yannakakis'),
                    ('gbfs', 'hmax', 'full_reducer')],
    },
    {
        # A pure chain: the transitive-closure fixpoint needs seven rounds,
        # exercising the delta iteration of the semi-naive axiom evaluation.
        'instance': 'domains/axioms-reachability/prob04.pddl',
        'label': 'axioms-reachability-04',
        'cost': 7,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('gbfs', 'ff', 'full_reducer'),
                    ('gbfs', 'add', 'yannakakis')],
        'required_output_by_config': {
            ('gbfs', 'ff', 'full_reducer'): ['Initial heuristic value 7'],
            ('gbfs', 'add', 'yannakakis'): ['Initial heuristic value 7'],
        },
    },
    {
        # Mutually recursive nullary derived predicates: exercises the
        # full-re-evaluation trigger for nullary recursive dependencies in
        # the semi-naive axiom evaluation. (The FF value of 1 instead of 2
        # is a pre-existing undercount for parameterless actions without
        # preconditions, whose empty-body rules become EDB facts; the same
        # value results without any axioms.)
        'instance': 'domains/axioms-nullary-rec/prob01.pddl',
        'label': 'axioms-nullary-rec-01',
        'cost': 2,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('gbfs', 'add', 'full_reducer'),
                    ('gbfs', 'hmax', 'yannakakis'),
                    ('gbfs', 'ff', 'full_reducer')],
        'required_output_by_config': {
            ('gbfs', 'add', 'full_reducer'): ['Initial heuristic value 2'],
            ('gbfs', 'hmax', 'yannakakis'): ['Initial heuristic value 2'],
            ('gbfs', 'ff', 'full_reducer'): ['Initial heuristic value 1'],
        },
    },
    {
        # Two strata (marked-pair feeds special), an inequality literal in
        # an axiom body, and a constant in an axiom body.
        'instance': 'domains/axioms-strata/prob01.pddl',
        'label': 'axioms-strata-01',
        'cost': 3,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'yannakakis'),
                    ('astar', 'blind', 'full_reducer'),
                    ('gbfs', 'add', 'full_reducer'),
                    ('gbfs', 'ff', 'full_reducer')],
    },
    {
        # Stratified negation: negated fluent in an axiom body, a negated
        # derived predicate in an axiom body (three strata), and finish
        # using the top-stratum derived predicate positively.
        'instance': 'domains/axioms-negation/prob01.pddl',
        'label': 'axioms-negation-01',
        'cost': 2,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'yannakakis'),
                    ('gbfs', 'add', 'full_reducer'),
                    ('gbfs', 'ff', 'full_reducer')],
    },
    {
        # Negated derived predicate in an action precondition.
        'instance': 'domains/axioms-negation/prob02.pddl',
        'label': 'axioms-negation-02',
        'cost': 1,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'full_reducer')],
    },
    {
        # rescue only before making c1 safe, finish only after.
        'instance': 'domains/axioms-negation/prob03.pddl',
        'label': 'axioms-negation-03',
        'cost': 3,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('astar', 'blind', 'yannakakis'),
                    ('gbfs', 'add', 'full_reducer'),
                    ('gbfs', 'hmax', 'full_reducer'),
                    ('gbfs', 'ff', 'full_reducer'),
                    ('gbfs', 'rff', 'yannakakis')],
        'required_output_by_config': {
            ('gbfs', 'add', 'full_reducer'): ['Initial heuristic value 2'],
            ('gbfs', 'hmax', 'full_reducer'): ['Initial heuristic value 1'],
            ('gbfs', 'ff', 'full_reducer'): ['Initial heuristic value 2'],
        },
    },
    {
        # Universally quantified goal (negated auxiliary derived atom in
        # the goal).
        'instance': 'domains/axioms-negation/prob04.pddl',
        'label': 'axioms-negation-04',
        'cost': 2,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('gbfs', 'ff', 'full_reducer'),
                    ('gbfs', 'add', 'yannakakis')],
    },
    {
        # Universally quantified axiom body (the philosophers 'blocked'
        # pattern): normalizes to negation over an auxiliary derived
        # predicate with a negated fluent in its body.
        'instance': 'domains/axioms-forall-body/prob01.pddl',
        'label': 'axioms-forall-body-01',
        'cost': 3,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'yannakakis'),
                    ('gbfs', 'ff', 'full_reducer'),
                    ('gbfs', 'add', 'full_reducer')],
    },
    {
        # Universally quantified action precondition, no derived predicate
        # in the PDDL at all.
        'instance': 'domains/forall-preconditions/prob01.pddl',
        'label': 'forall-preconditions-01',
        'cost': 3,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'full_reducer'),
                    ('gbfs', 'ff', 'yannakakis'),
                    ('gbfs', 'add', 'full_reducer')],
    },
    {
        # Existentially quantified action precondition: the extra parameter
        # of grab is not external, so the plan prints (grab) without
        # arguments and must still validate.
        'instance': 'domains/forall-preconditions/prob02.pddl',
        'label': 'forall-preconditions-02',
        'cost': 2,
        'validate': True,
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'yannakakis'),
                    ('gbfs', 'ff', 'full_reducer')],
    },
    {
        # Axioms combined with object creation: the recursive reach chain
        # is derived through freshly created objects, and the negated
        # precondition and inequality filter over them. Only blind and
        # goalcount support object creation, and VAL cannot parse plans
        # with created objects, so validation is skipped.
        'instance': 'domains/axioms-object-creation/prob01.pddl',
        'label': 'axioms-object-creation-01',
        'cost': 3,
        'validate': False,
        'configs': [('bfs', 'blind', 'full_reducer'),
                    ('bfs', 'blind', 'yannakakis'),
                    ('gbfs', 'goalcount', 'full_reducer')],
    },
    {
        # Creation-aware search engines (creation_aware_search.h): every
        # preset must find a plan; the engine replays each plan from the
        # initial state before reporting it ('Objects created by the plan').
        'instance': 'domains/object-creation-search/prob01.pddl',
        'label': 'object-creation-search-presets',
        'cost': None,
        'validate': False,
        'required_output': ['Creation-aware search: key=', 'Objects created by the plan',
                            'Solution found.'],
        'configs': [(s, 'goalcount', 'yannakakis') for s in
                    ['oc-gbfs', 'ocb-gbfs', 'ocb-gbfs-budget', 'oct-gbfs', 'ocw-gbfs',
                     'ocs-gbfs', 'ocs-gbfs-bias', 'ocd-gbfs', 'ocd-gbfs-stall',
                     'ocd-gbfs-empty']],
    },
    {
        # Anytime mode runs until the cost bound empties the open list, so
        # the last plan is optimal (13, one truck), also with deferred
        # creation, a creation bound and redundant-creation pruning.
        'instance': 'domains/object-creation-search/prob01.pddl',
        'label': 'object-creation-search-anytime',
        'cost': 13,
        'validate': False,
        'required_output': ['Search space exhausted under the cost bound',
                            'Objects created by the plan: 1'],
        'configs': [('oc-gbfs', 'goalcount', 'yannakakis'),
                    ('ocb-gbfs', 'goalcount', 'yannakakis'),
                    ('ocd-gbfs', 'goalcount', 'full_reducer'),
                    ('ocd-gbfs-empty', 'blind', 'yannakakis'),
                    ('ocs-gbfs-bias', 'goalcount', 'join')],
        'extra_args_by_config': {
            ('oc-gbfs', 'goalcount', 'yannakakis'): ['--param', 'oc_anytime=1'],
            ('ocb-gbfs', 'goalcount', 'yannakakis'): ['--param', 'oc_anytime=1'],
            ('ocd-gbfs', 'goalcount', 'full_reducer'): ['--param', 'oc_anytime=1'],
            ('ocd-gbfs-empty', 'blind', 'yannakakis'): ['--param', 'oc_anytime=1',
                                                        '--param', 'oc_prune_fresh=1'],
            ('ocs-gbfs-bias', 'goalcount', 'join'): ['--param', 'oc_anytime=1',
                                                     '--param', 'oc_prune_fresh=1'],
        },
    },
    {
        # Redundant-creation pruning (fresh_object_pruning.h) preserves the
        # optimal cost and works with the existing engines.
        'instance': 'domains/object-creation-search/prob01.pddl',
        'label': 'object-creation-search-pruning',
        'cost': 13,
        'validate': False,
        'required_output': ['Fresh-object pruning: schema buy-truck: rule G '
                            '(exact fresh twins, threshold 1)'],
        'configs': [('bfs', 'blind', 'yannakakis'),
                    ('bfs', 'blind', 'full_reducer'),
                    ('astar', 'blind', 'join')],
        'extra_args_by_config': {
            (s, 'blind', g): ['--param', 'oc_prune_fresh=1']
            for s, g in [('bfs', 'yannakakis'), ('bfs', 'full_reducer'), ('astar', 'join')]
        },
    },
    {
        # Same task without pruning: the reference optimal cost.
        'instance': 'domains/object-creation-search/prob01.pddl',
        'label': 'object-creation-search-reference',
        'cost': 13,
        'validate': False,
        'configs': [('bfs', 'blind', 'yannakakis')],
    },
    {
        # Duplicate detection modulo renaming of created objects
        # (--param sym-canonical=1): the interchangeable couriers collapse
        # the 1145 states that plain bfs registers to 236, the plan found on
        # canonical states is translated back and replay-validated by the
        # planner ("Plan validation: OK"), and the optimal cost is kept.
        'instance': 'domains/object-creation-symmetry/prob01.pddl',
        'label': 'object-creation-symmetry-01',
        'cost': 9,
        'validate': False,
        'configs': [('bfs', 'blind', 'yannakakis'),
                    ('astar', 'blind', 'full_reducer'),
                    ('gbfs', 'goalcount', 'yannakakis'),
                    ('lazy', 'goalcount', 'yannakakis')],
        'required_output': ['Plan validation: OK'],
        'extra_args_by_config': {
            ('bfs', 'blind', 'yannakakis'): ['--param', 'sym-canonical=1'],
            ('astar', 'blind', 'full_reducer'): ['--param', 'sym-canonical=1'],
            ('gbfs', 'goalcount', 'yannakakis'): ['--param', 'sym-canonical=1'],
            ('lazy', 'goalcount', 'yannakakis'): ['--param', 'sym-canonical=1'],
        },
        'required_output_by_config': {
            ('bfs', 'blind', 'yannakakis'): ['Number of registered states: 236'],
            ('astar', 'blind', 'full_reducer'): ['Number of registered states: 236'],
        },
    },
    {
        # Garbage collection of dead created objects (--param p3-gc=1,
        # symmetry/garbage.h): cutting and shipping rods delete every atom
        # of a rod but its type atoms. The analysis proves rods collectable,
        # blind A* registers 66 states instead of 876 at the same optimal
        # cost, and lazy-po + ff, which never terminates on this task
        # without it, finds a plan. All plans are replay-validated.
        'instance': 'domains/object-creation-garbage/prob01.pddl',
        'label': 'object-creation-garbage-01',
        'cost': 16,
        'validate': False,
        'configs': [('astar', 'blind', 'yannakakis'),
                    ('bfs', 'blind', 'full_reducer')],
        'required_output': ['Plan validation: OK',
                            'objects born with {type@object, type@rod}: collectable'],
        'extra_args_by_config': {
            ('astar', 'blind', 'yannakakis'): ['--param', 'p3-gc=1'],
            ('bfs', 'blind', 'full_reducer'): ['--param', 'p3-gc=1'],
        },
        'required_output_by_config': {
            ('astar', 'blind', 'yannakakis'): ['Number of registered states: 66'],
        },
    },
    {
        'instance': 'domains/object-creation-garbage/prob01.pddl',
        'label': 'object-creation-garbage-01-lazy',
        'cost': None,
        'validate': False,
        'configs': [('lazy-po', 'ff', 'yannakakis'), ('lazy-po', 'ff', 'join')],
        'required_output': ['Plan validation: OK'],
        'extra_args_by_config': {
            ('lazy-po', 'ff', 'yannakakis'): ['--param', 'p3-gc=1'],
            # Fair alternation of the open lists alone also terminates.
            ('lazy-po', 'ff', 'join'): ['--param', 'p3-alt=1', '--param', 'sym-validate=1'],
        },
    },
    {
        # Objects that must NOT be collected: an unused colour has only
        # birth atoms, but the paint action binds its colour parameter by
        # birth atoms only, so the colour can still be used.
        'instance': 'domains/object-creation-uncollectable/prob01.pddl',
        'label': 'object-creation-uncollectable-01',
        'cost': 25,
        'validate': False,
        'configs': [('astar', 'blind', 'yannakakis')],
        'required_output': ['Plan validation: OK', '0 of 1 birth sets collectable',
                            'Symmetry: dead objects dropped: 0'],
        'extra_args_by_config': {
            ('astar', 'blind', 'yannakakis'): ['--param', 'p3-gc=1'],
        },
    },
    {
        # The same task without canonicalization: pins the plain state count
        # so that the reduction above stays visible, and checks the replay
        # validation on its own (--param sym-validate=1).
        'instance': 'domains/object-creation-symmetry/prob01.pddl',
        'label': 'object-creation-symmetry-01-plain',
        'cost': 9,
        'validate': False,
        'configs': [('bfs', 'blind', 'yannakakis')],
        'required_output': ['Plan validation: OK', 'Number of registered states: 1145'],
        'extra_args_by_config': {
            ('bfs', 'blind', 'yannakakis'): ['--param', 'sym-validate=1'],
        },
    },
    {
        # Width-based search with novelty measures that abstract created
        # objects (--param nov-oc=..., novelty/object_creation_novelty.h):
        # signature, counting + partition, tie-breaking evaluator, and the
        # combination with the symmetry reduction. Plans are replayed by the
        # planner.
        'instance': 'domains/object-creation-symmetry/prob01.pddl',
        'label': 'object-creation-novelty-01',
        'cost': 9,
        'validate': False,
        'configs': [('bfws1', 'goalcount', 'yannakakis'),
                    ('bfws2', 'goalcount', 'yannakakis'),
                    ('bfws1', 'goalcount', 'full_reducer'),
                    ('bfws2', 'goalcount', 'full_reducer'),
                    ('bfws1', 'goalcount', 'join')],
        'required_output': ['Plan validation: OK', 'Object-creation novelty: variant='],
        'extra_args_by_config': {
            ('bfws1', 'goalcount', 'yannakakis'):
                ['--param', 'sym-validate=1', '--param', 'nov-oc=sig'],
            ('bfws2', 'goalcount', 'yannakakis'):
                ['--param', 'sym-validate=1', '--param', 'nov-oc=class',
                 '--param', 'nov-oc-count=2', '--param', 'nov-oc-part=classes'],
            ('bfws1', 'goalcount', 'full_reducer'):
                ['--param', 'sym-canonical=1', '--param', 'nov-oc=skip',
                 '--param', 'nov-oc-tiebreak=sig'],
            ('bfws2', 'goalcount', 'full_reducer'):
                ['--param', 'sym-canonical=1', '--param', 'nov-oc=sig',
                 '--param', 'nov-oc-sig-atoms=single'],
            ('bfws1', 'goalcount', 'join'):
                ['--param', 'sym-validate=1', '--param', 'nov-oc=class',
                 '--param', 'nov-oc-class=schema'],
        },
    },
    {
        # P2 options for the delete relaxation with object creation: Datalog
        # fixes (repeated head variables, constants before variables),
        # creation penalty, creation-aware lazy search and bounded Skolem
        # terms. Without p2-constfix the relaxation wrongly reports this
        # task as unsolvable. The exact initial value (penalty 100 + three
        # unit-cost actions) pins the relaxed plan down.
        'instance': 'domains/object-creation-p2/prob01.pddl',
        'label': 'object-creation-p2-01',
        'cost': 3,
        'validate': False,
        'configs': [('lazy-po', 'ff', 'yannakakis'),
                    ('lazy-po', 'ff', 'full_reducer'),
                    ('lazy', 'ff', 'join')],
        'required_output': ['Initial heuristic value 103'],
        'extra_args_by_config': {
            ('lazy-po', 'ff', 'yannakakis'):
                ['--param', 'p2-constfix=1', '--param', 'p2-create-penalty=100',
                 '--param', 'p2-eager-create=1', '--param', 'p2-defer-create=1'],
            ('lazy-po', 'ff', 'full_reducer'):
                ['--param', 'p2-constfix=1', '--param', 'p2-create-penalty=100',
                 '--param', 'w1_skolem_scope=all', '--param', 'p2-skolem-width=1',
                 '--param', 'p2-skolem-mask=1'],
            ('lazy', 'ff', 'join'):
                ['--param', 'p2-constfix=1', '--param', 'p2-create-penalty=100'],
        },
    },
    # Chase view of the delete relaxation with object creation
    # (dev/oc-chase-notes.md): frontier Skolem terms (chase-frontier), the
    # joint-acyclicity test (chase-scope=acyclic) and restricted-chase
    # blocking (chase-restricted). All are opt-in. h^max must stay
    # admissible under each of them, so A* returns the optimal cost of
    # blind A*; chase-restricted-check=1 additionally aborts the planner if
    # blocking ever lowers a heuristic value.
    {
        # make(?x ?junk) creates a box that only depends on ?x: 9 terms over
        # all parameters, 3 + 2 (the two head pieces of split) with frontier
        # terms. split consumes a created box: terms over all parameters
        # are cyclic, frontier terms jointly acyclic.
        'instance': 'domains/object-creation-chase-frontier/prob01.pddl',
        'label': 'object-creation-chase-frontier',
        'cost': 12,
        'validate': False,
        'configs': [('astar', 'blind', 'yannakakis'),
                    ('astar', 'hmax', 'yannakakis'),
                    ('astar', 'hmax', 'full_reducer'),
                    ('astar', 'hmax', 'join')],
        'extra_args_by_config': {
            ('astar', 'hmax', 'yannakakis'): ['--param', 'chase-report=1'],
            ('astar', 'hmax', 'full_reducer'): ['--param', 'chase-frontier=1',
                                                '--param', 'chase-report=1'],
            ('astar', 'hmax', 'join'): ['--param', 'chase-frontier=1',
                                        '--param', 'chase-scope=acyclic',
                                        '--param', 'chase-restricted=1',
                                        '--param', 'chase-restricted-check=1'],
        },
        'required_output_by_config': {
            ('astar', 'hmax', 'yannakakis'): [
                'Initial heuristic value 4',
                'split#2 ?v.1: term arguments (?b ?x ?y ?z), cyclic -> generic constant',
                'Skolem terms interned: 9'],
            ('astar', 'hmax', 'full_reducer'): [
                'Initial heuristic value 4',
                'make#0 ?v.0: term arguments (?x), acyclic, rank 0',
                'split#2 ?v.1: term arguments (?y), acyclic, rank 0',
                'split#2 ?v.2: term arguments (?z), acyclic, rank 0',
                'the delete relaxation is jointly acyclic',
                'Skolem terms interned: 5'],
            ('astar', 'hmax', 'join'): [
                'Initial heuristic value 4',
                'split#2 ?v.1: term arguments (?y), acyclic, rank 0 -> exact terms',
                'Skolem terms interned: 5',
                'Restricted chase: 3 head pieces checked',
                '0 with a higher value under blocking'],
        },
    },
    {
        'instance': 'domains/object-creation-chase-frontier/prob01.pddl',
        'label': 'object-creation-chase-frontier-satisficing',
        'cost': None,
        'validate': False,
        'configs': [('lazy-po', 'ff', 'yannakakis'),
                    ('gbfs', 'ff', 'yannakakis'),
                    ('gbfs', 'add', 'yannakakis')],
        'required_output': ['Plan validation: OK', 'Skolem terms interned: 5'],
        'extra_args_by_config': {
            (s, h, 'yannakakis'): ['--param', 'chase-frontier=1',
                                   '--param', 'chase-scope=acyclic',
                                   '--param', 'chase-restricted=1',
                                   '--param', 'sym-validate=1']
            for s, h in [('lazy-po', 'ff'), ('gbfs', 'ff'), ('gbfs', 'add')]
        },
    },
    {
        # Settlers fragment: jointly acyclic although not weakly acyclic
        # (the place and the new train share the position holds[0]). One
        # train term per place with frontier terms, one per (place, level)
        # over all parameters.
        'instance': 'domains/object-creation-chase-ja/prob01.pddl',
        'label': 'object-creation-chase-ja',
        'cost': 4,
        'validate': False,
        'configs': [('astar', 'blind', 'yannakakis'),
                    ('astar', 'hmax', 'yannakakis'),
                    ('astar', 'hmax', 'full_reducer'),
                    ('astar', 'hmax', 'join'),
                    ('lazy-po', 'ff', 'yannakakis')],
        'extra_args_by_config': {
            ('astar', 'hmax', 'yannakakis'): ['--param', 'chase-report=1'],
            ('astar', 'hmax', 'full_reducer'): ['--param', 'chase-frontier=1',
                                                '--param', 'chase-scope=acyclic'],
            ('astar', 'hmax', 'join'): ['--param', 'chase-frontier=1',
                                        '--param', 'chase-scope=acyclic',
                                        '--param', 'chase-restricted=1',
                                        '--param', 'chase-restricted-check=1'],
            ('lazy-po', 'ff', 'yannakakis'): ['--param', 'chase-frontier=1',
                                              '--param', 'chase-scope=acyclic',
                                              '--param', 'chase-restricted=1',
                                              '--param', 'sym-validate=1'],
        },
        'required_output_by_config': {
            ('astar', 'hmax', 'yannakakis'): [
                'Initial heuristic value 3',
                'build-train#0 ?v.0: term arguments (?p ?n), acyclic, rank 0',
                'Skolem terms interned: 4'],
            ('astar', 'hmax', 'full_reducer'): [
                'Initial heuristic value 3',
                'build-train#0 ?v.0: term arguments (?p), acyclic, rank 0 -> exact terms',
                'the delete relaxation is jointly acyclic',
                'Skolem terms interned: 2'],
            ('astar', 'hmax', 'join'): [
                'Initial heuristic value 3',
                'Skolem terms interned: 2',
                '0 with a higher value under blocking'],
            ('lazy-po', 'ff', 'yannakakis'): ['Plan validation: OK'],
        },
    },
    {
        # Example 1 of Correa (ICAPS 2025): an infinite chase. The test
        # reports the cycle and the depth bound stays in force; h^max is
        # exact (5) with depth 4, and generic constants close the chain of
        # five edges early (3 with depth 0, 4 with depth 1).
        'instance': 'domains/object-creation-chase-cyclic/prob01.pddl',
        'label': 'object-creation-chase-cyclic',
        'cost': 5,
        'validate': False,
        'configs': [('astar', 'blind', 'yannakakis'),
                    ('astar', 'hmax', 'yannakakis'),
                    ('astar', 'hmax', 'full_reducer'),
                    ('astar', 'hmax', 'join'),
                    ('lazy-po', 'ff', 'yannakakis')],
        'extra_args_by_config': {
            ('astar', 'hmax', 'yannakakis'): ['--param', 'chase-frontier=1',
                                              '--param', 'chase-scope=acyclic',
                                              '--param', 'w1_skolem_scope=all',
                                              '--param', 'w1_skolem_depth=4'],
            ('astar', 'hmax', 'full_reducer'): ['--param', 'chase-scope=acyclic',
                                                '--param', 'w1_skolem_depth=0'],
            ('astar', 'hmax', 'join'): ['--param', 'chase-frontier=1',
                                        '--param', 'chase-scope=acyclic',
                                        '--param', 'w1_skolem_scope=all',
                                        '--param', 'chase-restricted=1',
                                        '--param', 'chase-restricted-check=1'],
            ('lazy-po', 'ff', 'yannakakis'): ['--param', 'chase-frontier=1',
                                              '--param', 'chase-scope=acyclic',
                                              '--param', 'w1_skolem_scope=all',
                                              '--param', 'chase-restricted=1',
                                              '--param', 'sym-validate=1'],
        },
        'required_output_by_config': {
            ('astar', 'hmax', 'yannakakis'): [
                'extend#0 ?v.0: term arguments (?y), cyclic -> terms up to depth 4 (scope all)',
                'the delete relaxation is not jointly acyclic',
                'Initial heuristic value 5'],
            ('astar', 'hmax', 'full_reducer'): [
                'extend#0 ?v.0: term arguments (?x ?y), cyclic -> generic constant',
                'Initial heuristic value 3'],
            ('astar', 'hmax', 'join'): [
                'cyclic -> terms up to depth 1 (scope all)',
                'Initial heuristic value 4',
                '0 with a higher value under blocking'],
            ('lazy-po', 'ff', 'yannakakis'): ['Plan validation: OK'],
        },
    },
    {
        # Restricted chase: an empty truck stands at the headquarters, so
        # buying one is blocked in every evaluation and no Skolem truck is
        # ever interned.
        'instance': 'domains/object-creation-chase-reuse/prob01.pddl',
        'label': 'object-creation-chase-reuse-01',
        'cost': 3,
        'validate': False,
        'configs': [('astar', 'blind', 'yannakakis'),
                    ('astar', 'hmax', 'yannakakis'),
                    ('gbfs', 'ff', 'yannakakis')],
        'extra_args_by_config': {
            ('astar', 'hmax', 'yannakakis'): ['--param', 'chase-restricted=1',
                                              '--param', 'chase-restricted-check=1'],
            ('gbfs', 'ff', 'yannakakis'): ['--param', 'chase-restricted=1',
                                           '--param', 'sym-validate=1'],
        },
        'required_output_by_config': {
            ('astar', 'hmax', 'yannakakis'): [
                'Initial heuristic value 2',
                '0 with a higher value under blocking'],
            ('gbfs', 'ff', 'yannakakis'): [
                'Plan validation: OK',
                'Skolem terms interned: 0',
                'Restricted chase: blocked 3 of 3 creating piece instances'],
        },
    },
    {
        # The only truck is five moves away and buying costs 2: creation is
        # not blocked (a witness must not be more expensive than the
        # creation), a Skolem truck is interned and h^max is unchanged. With
        # p2-create-penalty=100 the creating atom costs 102 and is never
        # reached before the goal: no Skolem truck.
        'instance': 'domains/object-creation-chase-reuse/prob02.pddl',
        'label': 'object-creation-chase-reuse-02',
        'cost': 5,
        'validate': False,
        'configs': [('astar', 'blind', 'yannakakis'),
                    ('astar', 'hmax', 'yannakakis'),
                    ('gbfs', 'ff', 'yannakakis'),
                    ('gbfs', 'ff', 'full_reducer')],
        'extra_args_by_config': {
            ('astar', 'hmax', 'yannakakis'): ['--param', 'chase-restricted=1',
                                              '--param', 'chase-restricted-check=1'],
            ('gbfs', 'ff', 'yannakakis'): ['--param', 'chase-restricted=1',
                                           '--param', 'sym-validate=1'],
            ('gbfs', 'ff', 'full_reducer'): ['--param', 'chase-restricted=1',
                                             '--param', 'p2-create-penalty=100',
                                             '--param', 'sym-validate=1'],
        },
        'required_output_by_config': {
            ('astar', 'hmax', 'yannakakis'): [
                'Initial heuristic value 4',
                'Skolem terms interned: 1',
                'Restricted chase: blocked 0 of 2 creating piece instances',
                '0 with a higher value under blocking'],
            ('gbfs', 'ff', 'yannakakis'): [
                'Plan validation: OK',
                'Skolem terms interned: 1',
                'Restricted chase: blocked 4 of 6 creating piece instances'],
            ('gbfs', 'ff', 'full_reducer'): [
                'Plan validation: OK',
                'Skolem terms interned: 0'],
        },
    },
]

# The IPC derived-predicate domains that fall inside the supported fragment
# end to end (stratified negation plus quantified preconditions and goals).
# Optimal costs verified with Fast Downward (blind A*). Only run when the
# benchmarks are available.
IPC_AXIOM_PLAN_TESTS = [
    {
        'instance': 'philosophers/p01-phil2.pddl',
        'label': 'ipc-philosophers-p01',
        'cost': 18,
        'validate': True,
        'configs': [('bfs', 'blind', 'yannakakis'),
                    ('gbfs', 'ff', 'yannakakis')],
    },
    {
        'instance': 'optical-telegraphs/p01-opt2.pddl',
        'label': 'ipc-optical-telegraphs-p01',
        'cost': 28,
        'validate': True,
        'configs': [('gbfs', 'ff', 'yannakakis')],
    },
]

# Exhaustive searches with a known reachable state count: derived atoms are
# a function of the base fluents, so they must not affect duplicate
# detection. prob03's reachable state space is exactly the 16 subsets of
# buildable roads; more registered states would mean states differing only
# in derived atoms coexisted.
UNSOLVABLE_TESTS = [
    {
        # Regression: (in)equality filters must be applied even when the
        # join program has a single table (the join loop never runs then).
        'name': 'single-table-inequality-01',
        'instance': 'domains/inequality/prob01.pddl',
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'full_reducer'),
                    ('bfs', 'blind', 'yannakakis')],
        'required_output': ['No solution found!',
                           'Number of registered states: 2'],
    },
    {
        # (done) needs an unmarked special object; c1 is marked forever.
        # An invalid plan here means a negated precondition was ignored.
        'name': 'negated-preconditions-02',
        'instance': 'domains/negated-preconditions/prob02.pddl',
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'full_reducer'),
                    ('bfs', 'blind', 'yannakakis')],
        'required_output': ['No solution found!',
                           'Number of registered states: 16'],
    },
    {
        'name': 'axioms-reachability-03-duplicates',
        'instance': 'domains/axioms-reachability/prob03.pddl',
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'full_reducer')],
        'required_output': ['No solution found!',
                           'Number of registered states: 16'],
    },
    {
        # Exercises delete effects: stale derived (above ...) atoms
        # surviving an unstack would raise the state count above 10.
        'name': 'axioms-above-03-stale-derived',
        'instance': 'domains/axioms-above/prob03.pddl',
        'configs': [('bfs', 'blind', 'join'),
                    ('bfs', 'blind', 'yannakakis')],
        'required_output': ['No solution found!',
                           'Number of registered states: 10'],
    },
]

# Tasks outside the supported axiom fragment: the translator must reject
# them with an informative message (and a non-zero exit code).
TRANSLATOR_REJECTION_TESTS = [
    {
        'name': 'axioms-not-stratifiable',
        'domain': 'domains/axioms-invalid/not-stratifiable-domain.pddl',
        'instance': 'domains/axioms-invalid/not-stratifiable-prob01.pddl',
        'expected_text': 'not stratifiable',
    },
    {
        'name': 'axioms-derived-in-effect',
        'domain': 'domains/axioms-invalid/derived-in-effect-domain.pddl',
        'instance': 'domains/axioms-invalid/derived-in-effect-prob01.pddl',
        'expected_text': 'appears in effect of action',
    },
    {
        'name': 'axioms-derived-in-init',
        'domain': 'domains/axioms-invalid/derived-in-init-domain.pddl',
        'instance': 'domains/axioms-invalid/derived-in-init-prob01.pddl',
        'expected_text': 'appears in :init fact',
    },
]

# The psr domains still fall outside the supported fragment: their wait
# action has a universally quantified conditional effect. They must be
# rejected cleanly. Only run when the benchmarks are available.
DOWNWARD_BENCHMARKS = os.environ.get('DOWNWARD_BENCHMARKS')
IPC_AXIOM_REJECTION_TESTS = [
    {
        'name': 'ipc-psr-middle',
        'domain': 'psr-middle/domain.pddl',
        'instance': 'psr-middle/p01-s17-n2-l2-f30.pddl',
        'expected_text': 'not supported',
    },
    {
        'name': 'ipc-psr-large',
        'domain': 'psr-large/domain.pddl',
        'instance': 'psr-large/p01-s29-n2-l5-f30.pddl',
        'expected_text': 'not supported',
    },
]

UNIT_TESTS = [
    {
        'name': 'axiom-stratification',
        'cmd': [sys.executable,
                str(BASEDIR / 'src' / 'translator' / 'tests' / 'test_axiom_rules.py')],
    },
]

CLI_OPTION_TESTS = [
    {
        'name': 'invalid-option',
        'args': ['--foo', 'bar', '-s', 'bfs', '-e', 'blind', '-g', 'join', '-f', 'missing'],
        'expected_code': 1,
        'expected_text': "Unknown option '--foo'.",
    },
    {
        'name': 'invalid-seed',
        'args': ['--seed', 'foo', '-s', 'bfs', '-e', 'blind', '-g', 'join', '-f', 'missing'],
        'expected_code': 1,
        'expected_text': "Invalid unsigned integer value 'foo' for option --seed.",
    },
    {
        'name': 'bool-inline-value',
        'args': ['--full-novelty-check=0',
                 '--novelty-early-stop=false',
                 '-s', 'bfs',
                 '-e', 'blind',
                 '-g', 'join',
                 '-f', 'missing'],
        'expected_code': 33,
        'expected_text': 'Error opening the task file: missing',
    },
]


@dataclass
class TestResult:
    name: str
    domain: str
    instance_name: str
    config: str
    passed: bool
    wall_time: float
    peak_memory_kb: Optional[int]
    expected_cost: Optional[int]
    found_cost: Optional[int]
    plan_valid: Optional[bool]


class TestRun:
    def __init__(self,
                 instance,
                 config,
                 validate=True,
                 label=None,
                 required_output=None,
                 extra_args=None):
        self.instance = instance
        self.search = config[0]
        self.heuristic = config[1]
        self.generator = config[2]
        self.validate = validate
        self.label = label
        self.required_output = required_output or []
        self.extra_args = extra_args or []

    def get_config(self):
        return "{}, {}, and {}".format(self.search,
                                       self.heuristic,
                                       self.generator)

    @property
    def name(self):
        if self.label is not None:
            instance_short = self.label
        else:
            instance_short = Path(self.instance).stem
        return "{}[{},{},{}]".format(instance_short, self.search,
                                     self.heuristic, self.generator)

    @property
    def domain(self):
        """Extract domain name from path like 'domains/blocks/prob.pddl'."""
        return Path(self.instance).parts[1]

    @property
    def instance_name(self):
        return Path(self.instance).stem

    @property
    def config(self):
        return "{},{},{}".format(self.search, self.heuristic, self.generator)

    def __str__(self):
        return "{} with {}".format(self.instance, self.get_config())

    def run(self):
        """Run the planner and return (output_bytes, wall_time_s, peak_memory_kb)."""
        cmd = [str(BASEDIR / 'powerlifted.py'),
               '-i', str(BASEDIR / 'dev' / self.instance),
               '-s', self.search,
               '-e', self.heuristic,
               '-g', self.generator]
        if self.validate:
            cmd.append('--validate')
        cmd.extend(self.extra_args)

        start = timeit.default_timer()
        # Use GNU time to capture peak RSS if available
        time_bin = '/usr/bin/time'
        peak_kb = None
        if os.path.isfile(time_bin):
            time_output_file = '/tmp/powerlifted_test_time.tmp'
            full_cmd = [time_bin, '-v', '-o', time_output_file] + cmd
            output = subprocess.check_output(full_cmd, stderr=subprocess.STDOUT)
            wall_time = timeit.default_timer() - start
            try:
                with open(time_output_file) as f:
                    for line in f:
                        if 'Maximum resident set size' in line:
                            peak_kb = int(line.strip().split()[-1])
            except (OSError, ValueError):
                pass
        else:
            output = subprocess.check_output(cmd, stderr=subprocess.STDOUT)
            wall_time = timeit.default_timer() - start

        return output, wall_time, peak_kb

    def evaluate(self, output, optimal_cost, wall_time, peak_kb):
        """Evaluate output and return a TestResult."""
        plan_length_found = None
        plan_valid = None
        decoded_output = output.decode('utf-8', errors='replace')
        for line in output.splitlines():
            if b'Total plan cost:' in line:
                plan_length_found = int(line.split()[3])
            if b'Plan valid' in line:
                plan_valid = True

        passed = True
        if optimal_cost is not None:
            passed = (plan_length_found == optimal_cost)
        elif plan_length_found is None:
            passed = False
        if self.validate and not plan_valid:
            passed = False
        elif plan_valid is False:
            passed = False
        for marker in self.required_output:
            if marker not in decoded_output:
                passed = False

        status = "PASSED" if passed else "FAILED"
        details = ""
        if not passed:
            if optimal_cost is not None and plan_length_found != optimal_cost:
                details += " [expected: {}, found: {}]".format(
                    optimal_cost, plan_length_found)
            elif optimal_cost is None and plan_length_found is None:
                details += " [plan cost not reported]"
            if self.validate and not plan_valid:
                details += " [plan was not validated]"
            elif plan_valid is False:
                details += " [VAL did not validate the plan]"
            for marker in self.required_output:
                if marker not in decoded_output:
                    details += " [missing output: '{}']".format(marker)

        time_str = "{:.2f}s".format(wall_time)
        mem_str = "{:.1f}MB".format(peak_kb / 1024) if peak_kb else "N/A"
        print("{} {} (time: {}, mem: {}){}".format(
            status, self, time_str, mem_str, details))

        return TestResult(
            name=self.name,
            domain=self.domain,
            instance_name=self.instance_name,
            config=self.config,
            passed=passed,
            wall_time=wall_time,
            peak_memory_kb=peak_kb,
            expected_cost=optimal_cost,
            found_cost=plan_length_found,
            plan_valid=plan_valid,
        )

    def remove_plan_file(self):
        for plan_file in ('sas_plan', 'plan'):
            if os.path.isfile(plan_file):
                os.remove(plan_file)
        for plan_path in Path('.').glob('plan.*'):
            if plan_path.is_file():
                plan_path.unlink()


def run_cli_option_test(test):
    search_binary = BASEDIR / 'builds' / 'release' / 'search' / 'search'
    cmd = [str(search_binary)] + test['args']
    start = timeit.default_timer()
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False)
    wall_time = timeit.default_timer() - start
    output = proc.stdout.decode('utf-8', errors='replace')

    passed = proc.returncode == test['expected_code'] and test['expected_text'] in output
    status = 'PASSED' if passed else 'FAILED'
    details = ''
    if proc.returncode != test['expected_code']:
        details += ' [expected exit: {}, found: {}]'.format(
            test['expected_code'], proc.returncode)
    if test['expected_text'] not in output:
        details += " [missing output: '{}']".format(test['expected_text'])

    print("{} cli option test '{}' (time: {:.2f}s){}".format(
        status, test['name'], wall_time, details))

    return TestResult(
        name='cli-option-{}'.format(test['name']),
        domain='cli',
        instance_name=test['name'],
        config='search-options',
        passed=passed,
        wall_time=wall_time,
        peak_memory_kb=None,
        expected_cost=None,
        found_cost=None,
        plan_valid=None,
    )


def run_translator_rejection_test(test, base_dir):
    """Run the translator alone and expect a clean rejection."""
    translator = BASEDIR / 'src' / 'translator' / 'translate.py'
    output_file = '/tmp/powerlifted_test_rejection.out'
    cmd = [sys.executable, str(translator),
           str(base_dir / test['domain']), str(base_dir / test['instance']),
           '--output-file', output_file]
    start = timeit.default_timer()
    proc = subprocess.run(cmd, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, check=False)
    wall_time = timeit.default_timer() - start
    output = proc.stdout.decode('utf-8', errors='replace')
    if os.path.isfile(output_file):
        os.remove(output_file)

    passed = proc.returncode != 0 and test['expected_text'] in output
    status = 'PASSED' if passed else 'FAILED'
    details = ''
    if proc.returncode == 0:
        details += ' [translator unexpectedly succeeded]'
    if test['expected_text'] not in output:
        details += " [missing output: '{}']".format(test['expected_text'])

    print("{} translator rejection test '{}' (time: {:.2f}s){}".format(
        status, test['name'], wall_time, details))

    return TestResult(
        name='rejection-{}'.format(test['name']),
        domain='translator',
        instance_name=test['name'],
        config='rejection',
        passed=passed,
        wall_time=wall_time,
        peak_memory_kb=None,
        expected_cost=None,
        found_cost=None,
        plan_valid=None,
    )


def run_unsolvable_test(test):
    """Run configurations expected to exhaust the search space without a
    plan, checking required output markers (e.g. the registered state
    count)."""
    results = []
    for config in test['configs']:
        cmd = [str(BASEDIR / 'powerlifted.py'),
               '-i', str(BASEDIR / 'dev' / test['instance']),
               '-s', config[0], '-e', config[1], '-g', config[2]]
        start = timeit.default_timer()
        proc = subprocess.run(cmd, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, check=False)
        wall_time = timeit.default_timer() - start
        output = proc.stdout.decode('utf-8', errors='replace')

        missing = [m for m in test['required_output'] if m not in output]
        passed = not missing
        status = 'PASSED' if passed else 'FAILED'
        details = ''
        for marker in missing:
            details += " [missing output: '{}']".format(marker)
        print("{} unsolvable test '{}' with {} (time: {:.2f}s){}".format(
            status, test['name'], ','.join(config), wall_time, details))

        results.append(TestResult(
            name='{}[{}]'.format(test['name'], ','.join(config)),
            domain='unsolvable',
            instance_name=test['name'],
            config=','.join(config),
            passed=passed,
            wall_time=wall_time,
            peak_memory_kb=None,
            expected_cost=None,
            found_cost=None,
            plan_valid=None,
        ))
    return results


def run_unit_test(test):
    start = timeit.default_timer()
    proc = subprocess.run(test['cmd'], stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, check=False)
    wall_time = timeit.default_timer() - start
    passed = proc.returncode == 0
    status = 'PASSED' if passed else 'FAILED'
    print("{} unit test '{}' (time: {:.2f}s)".format(
        status, test['name'], wall_time))
    if not passed:
        print(proc.stdout.decode('utf-8', errors='replace'))

    return TestResult(
        name='unit-{}'.format(test['name']),
        domain='unit',
        instance_name=test['name'],
        config='unit',
        passed=passed,
        wall_time=wall_time,
        peak_memory_kb=None,
        expected_cost=None,
        found_cost=None,
        plan_valid=None,
    )


def run_plan_test_cases(results, test_cases):
    for test_case in test_cases:
        for config in test_case['configs']:
            required_output = list(test_case.get('required_output', []))
            required_output.extend(test_case.get('required_output_by_config', {}).get(config, []))
            test = TestRun(test_case['instance'],
                           config,
                           validate=test_case['validate'],
                           label=test_case['label'],
                           required_output=required_output,
                           extra_args=test_case.get('extra_args_by_config', {}).get(config, []))
            try:
                output, wall_time, peak_kb = test.run()
                result = test.evaluate(output, test_case['cost'], wall_time, peak_kb)
            except subprocess.CalledProcessError as e:
                print("FAILED {} (process exited with code {})".format(
                    test, e.returncode))
                result = TestResult(
                    name=test.name,
                    domain=test.domain,
                    instance_name=test.instance_name,
                    config=test.config,
                    passed=False,
                    wall_time=0,
                    peak_memory_kb=None,
                    expected_cost=test_case['cost'],
                    found_cost=None,
                    plan_valid=None)
            results.append(result)
            test.remove_plan_file()


def print_summary_table(results, total_time):
    """Print a formatted summary table of all test results."""
    w = 100
    print("\n" + "=" * w)
    print("SUMMARY")
    print("=" * w)

    # Header
    print("{:<18} {:<25} {:<28} {:>6} {:>8} {:>8}".format(
        "Domain", "Instance", "Config", "Status", "Time", "Memory"))
    print("-" * w)

    for r in results:
        status = "OK" if r.passed else "FAIL"
        time_str = "{:.2f}s".format(r.wall_time)
        mem_str = "{:.1f}MB".format(r.peak_memory_kb / 1024) if r.peak_memory_kb else "N/A"
        print("{:<18} {:<25} {:<28} {:>6} {:>8} {:>8}".format(
            r.domain[:18], r.instance_name[:25], r.config[:28],
            status, time_str, mem_str))

    print("-" * w)
    passes = sum(1 for r in results if r.passed)
    failures = sum(1 for r in results if not r.passed)
    total = passes + failures
    times = [r.wall_time for r in results]
    print("Passed: {}/{}  |  Total time: {:.2f}s  |  "
          "Slowest: {:.2f}s  |  Mean: {:.2f}s".format(
              passes, total, total_time,
              max(times) if times else 0,
              sum(times) / len(times) if times else 0))
    if failures > 0:
        print("FAILED tests:")
        for r in results:
            if not r.passed:
                print("  - {}".format(r.name))
    print("=" * w)


def store_results(results, filepath):
    """Save timing results to a JSON file."""
    data = {}
    for r in results:
        data[r.name] = {
            'wall_time': r.wall_time,
            'peak_memory_kb': r.peak_memory_kb,
            'passed': r.passed,
        }
    with open(filepath, 'w') as f:
        json.dump(data, f, indent=2)
    print("Results saved to {}".format(filepath))


def compare_results(results, filepath):
    """Compare current results against previously saved results."""
    try:
        with open(filepath) as f:
            previous = json.load(f)
    except (OSError, json.JSONDecodeError) as e:
        print("Could not load results {}: {}".format(filepath, e))
        return

    w = 100
    print("\n" + "=" * w)
    print("COMPARISON vs: {}".format(filepath))
    print("=" * w)
    print("{:<18} {:<25} {:<28} {:>10} {:>10} {:>10}".format(
        "Domain", "Instance", "Config", "Previous", "Current", "Change"))
    print("-" * w)

    for r in results:
        if r.name not in previous:
            print("{:<18} {:<25} {:<28} {:>10} {:>10} {:>10}".format(
                r.domain[:18], r.instance_name[:25], r.config[:28],
                "N/A", "{:.2f}s".format(r.wall_time), "new"))
            continue
        b = previous[r.name]
        b_time = b['wall_time']
        change = (r.wall_time - b_time) / b_time * 100 if b_time > 0 else 0
        marker = ""
        if change > 20:
            marker = " SLOWER"
        elif change < -20:
            marker = " FASTER"
        print("{:<18} {:<25} {:<28} {:>10} {:>10} {:>9.0f}%{}".format(
            r.domain[:18], r.instance_name[:25], r.config[:28],
            "{:.2f}s".format(b_time),
            "{:.2f}s".format(r.wall_time),
            change,
            marker))

    print("=" * w)


def parse_options():
    parser = argparse.ArgumentParser(
        description='Run regression tests for the Powerlifted planner.')
    parser.add_argument('--minimal', action='store_true',
                        help='Use minimal test set.')
    parser.add_argument('--store-results', metavar='FILE',
                        help='Save timing results to a JSON file.')
    parser.add_argument('--compare-results', metavar='FILE',
                        help='Compare results against a previously saved JSON file.')
    return parser.parse_args()


if __name__ == '__main__':
    args = parse_options()

    plan_costs = dict(OPTIMAL_PLAN_COSTS)
    search_configs = list(SEARCH_CONFIGS)
    heuristic_configs = list(HEURISTIC_CONFIGS)
    generator_configs = list(GENERATOR_CONFIGS)
    heuristic_plan_tests = list(HEURISTIC_PLAN_TESTS)
    novelty_plan_tests = list(NOVELTY_PLAN_TESTS)

    if args.minimal:
        plan_costs = {'domains/blocks/probBLOCKS-4-0.pddl': 6,
                      'domains/gripper/prob01.pddl': 11,
                      'domains/movie/prob30.pddl': 7}
        search_configs = ['bfs', 'gbfs']
        heuristic_configs = ['blind']
        generator_configs = ['full_reducer', 'yannakakis']

    start = timeit.default_timer()
    results = []

    for instance, cost in plan_costs.items():
        for config in product(search_configs, heuristic_configs, generator_configs):
            test = TestRun(instance, config)
            try:
                output, wall_time, peak_kb = test.run()
                result = test.evaluate(output, cost, wall_time, peak_kb)
            except subprocess.CalledProcessError as e:
                print("FAILED {} (process exited with code {})".format(
                    test, e.returncode))
                result = TestResult(
                    name=test.name, domain=test.domain,
                    instance_name=test.instance_name, config=test.config,
                    passed=False, wall_time=0, peak_memory_kb=None,
                    expected_cost=cost, found_cost=None, plan_valid=None)
            results.append(result)
            test.remove_plan_file()

    run_plan_test_cases(results, SPECIAL_PLAN_TESTS)
    run_plan_test_cases(results, heuristic_plan_tests)
    run_plan_test_cases(results, novelty_plan_tests)
    run_plan_test_cases(results, NEGATED_PRECONDITION_TESTS)
    run_plan_test_cases(results, AXIOM_PLAN_TESTS)

    for unsolvable_test in UNSOLVABLE_TESTS:
        results.extend(run_unsolvable_test(unsolvable_test))

    for rejection_test in TRANSLATOR_REJECTION_TESTS:
        results.append(run_translator_rejection_test(
            rejection_test, BASEDIR / 'dev'))
    if DOWNWARD_BENCHMARKS:
        ipc_plan_tests = []
        for test in IPC_AXIOM_PLAN_TESTS:
            resolved = dict(test)
            resolved['instance'] = str(
                Path(DOWNWARD_BENCHMARKS) / test['instance'])
            ipc_plan_tests.append(resolved)
        run_plan_test_cases(results, ipc_plan_tests)
        for rejection_test in IPC_AXIOM_REJECTION_TESTS:
            results.append(run_translator_rejection_test(
                rejection_test, Path(DOWNWARD_BENCHMARKS)))
    else:
        print("Skipping IPC axiom tests (DOWNWARD_BENCHMARKS not set).")

    for unit_test in UNIT_TESTS:
        results.append(run_unit_test(unit_test))

    for cli_test in CLI_OPTION_TESTS:
        results.append(run_cli_option_test(cli_test))

    total_time = timeit.default_timer() - start
    print_summary_table(results, total_time)

    if args.store_results:
        store_results(results, args.store_results)

    if args.compare_results:
        compare_results(results, args.compare_results)

    failures = sum(1 for r in results if not r.passed)
    sys.exit(1 if failures > 0 else 0)
