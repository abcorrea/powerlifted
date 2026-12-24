#! /usr/bin/env python3

import copy
import sys

import options
import pddl

from collections import defaultdict

NOT_EQUAL_PREDICATE = "@not-equal"

class ConditionProxy:
    def clone_owner(self):
        clone = copy.copy(self)
        clone.owner = copy.copy(clone.owner)
        return clone

class PreconditionProxy(ConditionProxy):
    def __init__(self, action):
        self.owner = action
        self.condition = action.precondition
    def set(self, new_condition):
        self.owner.precondition = self.condition = new_condition
    def register_owner(self, task):
        task.actions.add(self.owner)
    def delete_owner(self, task):
        task.actions.remove(self.owner)
    def build_rules(self, rules, add_inequalities):
        action = self.owner
        rule_head = get_action_predicate(action)
        rule_body = condition_to_rule_body(action.parameters, self.condition, add_inequalities)
        rules.append((rule_body, rule_head, action))
    def get_type_map(self):
        # Powerlifted actions do not uniquify their variables upfront
        # (Action.uniquify_variables is disabled), so collect the type map
        # here: the action parameters plus the quantifier-bound variables of
        # the precondition. Storing the re-uniquified condition also renames
        # any bound variable that shadows an action parameter.
        type_map = dict((par.name, par.type_name)
                        for par in self.owner.parameters)
        self.set(self.condition.uniquify_variables(type_map))
        return type_map

class EffectConditionProxy(ConditionProxy):
    def __init__(self, action, effect):
        self.action = action
        self.owner = effect
        self.condition = effect.condition
    def set(self, new_condition):
        self.owner.condition = self.condition = new_condition
    def register_owner(self, task):
        self.action.effects.append(self.owner)
    def delete_owner(self, task):
        self.action.effects.remove(self.owner)
    def build_rules(self, rules,add_inequalities):
        effect = self.owner
        rule_head = effect.literal
        if not rule_head.negated:
            rule_body = [get_action_predicate(self.action)]
            rule_body += condition_to_rule_body([], self.condition, add_inequalities)
            rules.append((rule_body, rule_head, None))
    def get_type_map(self):
        return self.action.type_map

class AxiomConditionProxy(ConditionProxy):
    def __init__(self, axiom):
        self.owner = axiom
        self.condition = axiom.condition
    def set(self, new_condition):
        self.owner.condition = self.condition = new_condition
    def register_owner(self, task):
        task.axioms.append(self.owner)
    def delete_owner(self, task):
        task.axioms.remove(self.owner)
    def build_rules(self, rules,add_inequalities):
        axiom = self.owner
        app_rule_head = get_axiom_predicate(axiom)
        app_rule_body = condition_to_rule_body(axiom.parameters, self.condition, add_inequalities)
        rules.append((app_rule_body, app_rule_head))
        params = axiom.parameters[:axiom.num_external_parameters]
        eff_rule_head = pddl.Atom(axiom.name, [par.name for par in params])
        eff_rule_body = [app_rule_head]
        rules.append((eff_rule_body, eff_rule_head, None))
    def get_type_map(self):
        return self.owner.type_map

class GoalConditionProxy(ConditionProxy):
    def __init__(self, task):
        self.owner = task
        self.condition = task.goal
    def set(self, new_condition):
        self.owner.goal = self.condition = new_condition
    def register_owner(self, task):
        # this assertion should never trigger, because disjunctive
        # goals are now implemented with axioms
        # (see substitute_complicated_goal)
        assert False, "Disjunctive goals not (yet) implemented."
    def delete_owner(self, task):
        # this assertion should never trigger, because disjunctive
        # goals are now implemented with axioms
        # (see substitute_complicated_goal)
        assert False, "Disjunctive goals not (yet) implemented."
    def build_rules(self, rules, add_inequalities):
        rule_head = pddl.Atom("@goal-reachable", [])
        rule_body = condition_to_rule_body([], self.condition, add_inequalities)
        rules.append((rule_body, rule_head, None))
    def get_type_map(self):
        # HACK!
        # Method uniquify_variables HAS already been called (which is good).
        # We call it here again for its SIDE EFFECT of collecting the type_map
        # (which is bad). Having "top-level conditions" (currently, only goal
        # conditions, but might also include safety conditions and similar)
        # contained in a separate wrapper class that stores a type map might
        # be a better design.
        type_map = {}
        self.condition.uniquify_variables(type_map)
        return type_map


class TypesGraph(object):
    """
    Create a graph representing the hierarchy of types and supertypes.  Every
    type points to its supertype.
    """
    def __init__(self, types):
        # type is list of types and edges is a dictionary where
        # each type points to its supertype.
        self.types = types
        self.edges = self.create_graph(self.types)

    def create_graph(self, types):
        g = defaultdict(str)
        for t in types:
            g[t.name] = t.basetype_name
        return g


def get_action_predicate(action):
    name = action
    variables = [par.name for par in action.parameters]
    if isinstance(action.precondition, pddl.ExistentialCondition):
        variables += [par.name for par in action.precondition.parameters]
    return pddl.Atom(name, variables)

def get_axiom_predicate(axiom):
    name = axiom
    variables = [par.name for par in axiom.parameters]
    if isinstance(axiom.condition, pddl.ExistentialCondition):
        variables += [par.name for par in axiom.condition.parameters]
    return pddl.Atom(name, variables)

def all_conditions(task):
    for action in task.actions:
        yield PreconditionProxy(action)
        for effect in action.effects:
            yield EffectConditionProxy(action, effect)
    for axiom in task.axioms:
        yield AxiomConditionProxy(axiom)
    yield GoalConditionProxy(task)


def preprocess_types(task):
    # Makes sure that 'object' is the supertype of types
    # in the top of hierarchy
    types = set()
    basetypes = set()
    for t in task.types:
        types.add(t.name)
        basetypes.add(t.basetype_name)

    leftovers = basetypes - types
    for t in leftovers:
        if t is None: continue
        task.types.append(pddl.Type(t, 'object'))


# [0a] Remove actions that can never instantiated.
#
#  Remove actions where a parameter has a given type T but (i) there is
#  no object with such type in the object list and (ii) there is no object creation effect
#  that introduces an object with type T.
def remove_trivially_inapplicable_actions(task):

    preprocess_types(task)

    graph = TypesGraph(task.types)
    object_types_in_task = set()
    for obj in task.objects:
        type_name = obj.type_name
        object_types_in_task.add(type_name)
        while type_name != 'object':
            # While there is a supertype, append this to the list of types
            # appearing in any object of the task
            object_types_in_task.add(type_name)
            type_name = graph.edges[type_name]
    for action in task.actions:
        for eff in action.effects:
            for par in eff.parameters:
                type_name = par.type_name
                object_types_in_task.add(type_name)
                while type_name != 'object':
                    object_types_in_task.add(type_name)
                    type_name = graph.edges[type_name]

    new_actions = set()
    number_removals = 0
    for action in task.actions:
        keep_action = True
        for param in action.parameters:
            if param.type_name not in object_types_in_task:
                keep_action = False
        if keep_action:
            new_actions.add(action)
        else:
            number_removals += 1

    #print("Removed %d trivially inapplicable actions" % number_removals, file=sys.stderr)
    task.actions = new_actions

# [0b] Remove duplicated atoms from preconditions
def remove_duplicated_preconditions(task):
    for action in task.actions:
        precond = set()
        if not isinstance(action.precondition, pddl.Conjunction):
            continue
        for p in action.precondition.parts:
            precond.add(p)
        action.precondition.parts = tuple(precond)
    return



# [1] Remove universal quantifications from conditions.
#
# Replace, in a top-down fashion, <forall(vars, phi)> by <not(not-all-phi)>,
# where <not-all-phi> is a new axiom.
#
# <not-all-phi> is defined as <not(forall(vars,phi))>, which is of course
# translated to NNF. The parameters of the new axioms are exactly the free
# variables of <forall(vars, phi)>.

def remove_universal_quantifiers(task):
    def recurse(condition):
        # Uses new_axioms_by_condition and type_map from surrounding scope.
        if isinstance(condition, pddl.UniversalCondition):
            axiom_condition = condition.negate()
            parameters = sorted(axiom_condition.free_variables())
            typed_parameters = tuple(pddl.TypedObject(v, type_map[v]) for v in parameters)
            axiom = new_axioms_by_condition.get((axiom_condition, typed_parameters))
            if not axiom:
                condition = recurse(axiom_condition)
                axiom = task.add_axiom(list(typed_parameters), condition)
                new_axioms_by_condition[(condition, typed_parameters)] = axiom
            return pddl.NegatedAtom(axiom.name, parameters)
        else:
            new_parts = [recurse(part) for part in condition.parts]
            return condition.change_parts(new_parts)

    new_axioms_by_condition = {}
    for proxy in tuple(all_conditions(task)):
        # Cannot use generator because we add new axioms on the fly.
        if proxy.condition.has_universal_part():
            type_map = proxy.get_type_map()
            proxy.set(recurse(proxy.condition))


# [2] Pull disjunctions to the root of the condition.
#
# After removing universal quantifiers, the (k-ary generalization of the)
# following rules suffice for doing that:
# (1) or(phi, or(psi, psi'))      ==  or(phi, psi, psi')
# (2) exists(vars, or(phi, psi))  ==  or(exists(vars, phi), exists(vars, psi))
# (3) and(phi, or(psi, psi'))     ==  or(and(phi, psi), and(phi, psi'))
def build_DNF(task):
    def recurse(condition):
        disjunctive_parts = []
        other_parts = []
        for part in condition.parts:
            part = recurse(part)
            if isinstance(part, pddl.Disjunction):
                disjunctive_parts.append(part)
            else:
                other_parts.append(part)
        if not disjunctive_parts:
            return condition

        # Rule (1): Associativity of disjunction.
        if isinstance(condition, pddl.Disjunction):
            result_parts = other_parts
            for part in disjunctive_parts:
                result_parts.extend(part.parts)
            return pddl.Disjunction(result_parts)

        # Rule (2): Distributivity disjunction/existential quantification.
        if isinstance(condition, pddl.ExistentialCondition):
            parameters = condition.parameters
            result_parts = [pddl.ExistentialCondition(parameters, (part,))
                            for part in disjunctive_parts[0].parts]
            return pddl.Disjunction(result_parts)

        # Rule (3): Distributivity disjunction/conjunction.
        assert isinstance(condition, pddl.Conjunction)
        result_parts = [pddl.Conjunction(other_parts)]
        while disjunctive_parts:
            previous_result_parts = result_parts
            result_parts = []
            parts_to_distribute = disjunctive_parts.pop().parts
            for part1 in previous_result_parts:
                for part2 in parts_to_distribute:
                    result_parts.append(pddl.Conjunction((part1, part2)))
        return pddl.Disjunction(result_parts)

    for proxy in all_conditions(task):
        if proxy.condition.has_disjunction():
            proxy.set(recurse(proxy.condition).simplified())

# [3] Split conditions at the outermost disjunction.
def split_disjunctions(task):
    for proxy in tuple(all_conditions(task)):
        # Cannot use generator directly because we add/delete entries.
        if isinstance(proxy.condition, pddl.Disjunction):
            for part in proxy.condition.parts:
                new_proxy = proxy.clone_owner()
                new_proxy.set(part)
                new_proxy.register_owner(task)
            proxy.delete_owner(task)

# [4] Pull existential quantifiers out of conjunctions and group them.
#
# After removing universal quantifiers and creating the disjunctive form,
# only the following (representatives of) rules are needed:
# (1) exists(vars, exists(vars', phi))  ==  exists(vars + vars', phi)
# (2) and(phi, exists(vars, psi))       ==  exists(vars, and(phi, psi)),
#       if var does not occur in phi as a free variable.
def move_existential_quantifiers(task):
    def recurse(condition):
        existential_parts = []
        other_parts = []
        for part in condition.parts:
            part = recurse(part)
            if isinstance(part, pddl.ExistentialCondition):
                existential_parts.append(part)
            else:
                other_parts.append(part)
        if not existential_parts:
            return condition

        # Rule (1): Combine nested quantifiers.
        if isinstance(condition, pddl.ExistentialCondition):
            new_parameters = condition.parameters + existential_parts[0].parameters
            new_parts = existential_parts[0].parts
            return pddl.ExistentialCondition(new_parameters, new_parts)

        # Rule (2): Pull quantifiers out of conjunctions.
        assert isinstance(condition, pddl.Conjunction)
        new_parameters = []
        new_conjunction_parts = other_parts
        for part in existential_parts:
            new_parameters += part.parameters
            new_conjunction_parts += part.parts
        new_conjunction = pddl.Conjunction(new_conjunction_parts)
        return pddl.ExistentialCondition(new_parameters, (new_conjunction,))

    for proxy in all_conditions(task):
        if proxy.condition.has_existential_part():
            proxy.set(recurse(proxy.condition).simplified())


# [5a] Drop existential quantifiers from axioms, turning them
#      into parameters.

def eliminate_existential_quantifiers_from_axioms(task):
    # Note: This is very redundant with the corresponding method for
    # actions and could easily be merged if axioms and actions were
    # unified.
    for axiom in task.axioms:
        precond = axiom.condition
        if isinstance(precond, pddl.ExistentialCondition):
            # Copy parameter list, since it can be shared with
            # parameter lists of other versions of this axiom (e.g.
            # created when splitting up disjunctive preconditions).
            axiom.parameters = list(axiom.parameters)
            axiom.parameters.extend(precond.parameters)
            axiom.condition = precond.parts[0]


# [5b] Drop existential quantifiers from action preconditions,
#      turning them into action parameters (that don't form part of the
#      name of the action).

def eliminate_existential_quantifiers_from_preconditions(task):
    for action in task.actions:
        precond = action.precondition
        if isinstance(precond, pddl.ExistentialCondition):
            # Copy parameter list, since it can be shared with
            # parameter lists of other versions of this action (e.g.
            # created when splitting up disjunctive preconditions).
            action.parameters = list(action.parameters)
            action.parameters.extend(precond.parameters)
            action.precondition = precond.parts[0]

# [5c] Eliminate existential quantifiers from effect conditions
#
# For effect conditions, we replace "when exists(x, phi) then e" with
# "forall(x): when phi then e.
def eliminate_existential_quantifiers_from_conditional_effects(task):
    for action in task.actions:
        for effect in action.effects:
            condition = effect.condition
            if isinstance(condition, pddl.ExistentialCondition):
                effect.parameters = list(effect.parameters)
                effect.parameters.extend(condition.parameters)
                effect.condition = condition.parts[0]

def _substitute(condition, mapping):
    """Replace free variables of the condition according to mapping."""
    if isinstance(condition, pddl.Literal):
        return condition.rename_variables(mapping)
    if isinstance(condition, pddl.conditions.QuantifiedCondition):
        bound = set(par.name for par in condition.parameters)
        mapping = dict((k, v) for k, v in mapping.items() if k not in bound)
        return condition.__class__(
            condition.parameters,
            [_substitute(part, mapping) for part in condition.parts])
    if condition.parts:
        return condition.__class__(
            [_substitute(part, mapping) for part in condition.parts])
    return condition


def expand_goal_quantifiers(task):
    """Replace "forall (?x - t) phi" in the goal by the conjunction of phi
    over the objects of type t, for the types t of which no object can be
    created (no action has a ':new' variable of type t or of a subtype of
    t). For these types the set of objects is the same in every state, so
    the expansion is equivalent. Quantifiers over types that can be created
    are left alone (and are compiled into axioms later)."""
    supertype = dict((t.name, t.basetype_name) for t in task.types)

    def ancestors(type_name):
        result = set()
        while type_name is not None and type_name not in result:
            result.add(type_name)
            type_name = supertype.get(type_name)
        return result

    creatable = set()
    for action in task.actions:
        for effect in action.effects:
            for fresh in getattr(effect, "parameters", []):
                creatable |= ancestors(fresh.type_name)

    def expand(condition):
        parts = [expand(part) for part in condition.parts]
        if isinstance(condition, pddl.UniversalCondition) and \
                all(par.type_name not in creatable for par in condition.parameters):
            instances = list(parts)
            for par in condition.parameters:
                objects = [obj.name for obj in task.objects
                           if par.type_name in ancestors(obj.type_name)]
                instances = [_substitute(inst, {par.name: obj})
                             for inst in instances for obj in objects]
            return pddl.Conjunction(instances)
        if isinstance(condition, pddl.Literal) or not condition.parts:
            return condition
        if isinstance(condition, pddl.conditions.QuantifiedCondition):
            return condition.__class__(condition.parameters, parts)
        return condition.__class__(parts)

    task.goal = expand(task.goal).simplified()


def substitute_complicated_goal(task):
    goal = task.goal
    if isinstance(goal, pddl.Literal):
        return
    elif isinstance(goal, pddl.Conjunction):
        for item in goal.parts:
            if not isinstance(item, pddl.Literal):
                break
        else:
            return
    new_axiom = task.add_axiom([], goal)
    task.goal = pddl.Atom(new_axiom.name, new_axiom.parameters)


def sort_actions(task):
    # Sort actions to guarantee deterministic ordering
    return sorted(list(task.actions), key=lambda x: str(x))

# Combine Steps [1], [2], [3], [4], [5] and do some additional verification
# that the task makes sense.

def normalize(task):
    # Note: Many of these functions are kept here in the hope one day we will deal with full
    # PDDL syntax. They are originally from Fast Downward -- as most of the translator.
    remove_trivially_inapplicable_actions(task)
    remove_duplicated_preconditions(task)
    if options.expand_goal_quantifiers:
        expand_goal_quantifiers(task)
    remove_universal_quantifiers(task)
    substitute_complicated_goal(task)
    build_DNF(task)
    split_disjunctions(task)
    move_existential_quantifiers(task)
    eliminate_existential_quantifiers_from_axioms(task)
    eliminate_existential_quantifiers_from_preconditions(task)
    eliminate_existential_quantifiers_from_conditional_effects(task)
    normalize_action_costs(task)
    verify_axiom_predicates(task)

def normalize_action_costs(task):
    # If all actions have "None" as cost, then we map it to a unit cost domain.
    # We do not rely on checking if the domain has a function "total-cost" or not, as we plan to
    # allow more functions in the future.
    unit_cost = True
    for action in task.actions:
        if action.cost is not None:
            unit_cost = False
            break
    if unit_cost:
        for action in task.actions:
            action.cost = 1

def verify_axiom_predicates(task):
    # Verify that derived predicates are not used in :init or
    # action effects.
    axiom_names = set()
    for axiom in task.axioms:
        axiom_names.add(axiom.name)

    for fact in task.init:
        # Note that task.init can contain the assignment to (total-cost)
        # in addition to regular atoms.
        if getattr(fact, "predicate", None) in axiom_names:
            raise SystemExit(
                "error: derived predicate %r appears in :init fact '%s'" %
                (fact.predicate, fact))

    for action in task.actions:
        for effect in action.effects:
            if effect.literal.predicate in axiom_names:
                raise SystemExit(
                    "error: derived predicate %r appears in effect of action %r" %
                    (effect.literal.predicate, action.name))


# [6] Build rules for exploration component.
def build_exploration_rules(task, add_inequalities):
    result = []
    for proxy in all_conditions(task):
        proxy.build_rules(result, add_inequalities)
    return result


def condition_to_rule_body(parameters, condition, add_inequalities):
    result = []
    for par in parameters:
        result.append(par.get_atom())
    if not isinstance(condition, pddl.Truth):
        if isinstance(condition, pddl.ExistentialCondition):
            for par in condition.parameters:
                result.append(par.get_atom())
            condition = condition.parts[0]
        if isinstance(condition, pddl.Conjunction):
            parts = condition.parts
        else:
            parts = (condition,)
        for part in parts:
            if isinstance(part, pddl.Falsity):
                # Use an atom in the body that is always false because
                # it is not initially true and doesn't occur in the
                # head of any rule.
                return [pddl.Atom("@always-false", [])]
            assert isinstance(part, pddl.Literal), "Condition not normalized: %r" % part
            if not part.negated:
                result.append(part)
            else:
                if add_inequalities and part.predicate == '=':
                    new_part = copy.deepcopy(part)
                    new_part.predicate = NOT_EQUAL_PREDICATE
                    result.append(new_part)
    return result

if __name__ == "__main__":
    import pddl_parser
    task = pddl_parser.open()
    normalize(task)
    task.dump()
