"""What the engines are asked about each feature (#602, docs/design/engine-tests.md): the questions in Tools/test-features.json.
The CI runs Tools/Write-FeatureGraph.py with this file alone, so it imports nothing of liberatools."""
import collections

ENGINE_KINDS = ('godot', 'unity', 'unreal')
SHARED_PLAYERS = {'godot': 'engine_tests', 'unity': 'LiberaFx.Unity.Editor.LiberaEngineTests.Run', 'unreal': 'Libera.EngineTests'}


def with_questions(data: dict) -> dict:
    """The graph with the engines' tests filled in: they follow from the questions of a feature and the ones it names (#602)."""
    questions = {name: question for feature in data['features'] for name, question in feature.get('questions', {}).items()}
    for feature in data['features']:
        for part, names in (('tests', [*feature.get('questions', {}), *feature.get('alsoAsks', [])]), ('smoke', feature.get('smokeQuestions', []))):
            for kind in ENGINE_KINDS:
                found = dict.fromkeys(test for name in names if name in questions
                                      for test in (questions[name].get(kind, []) if questions[name] else [SHARED_PLAYERS[kind]]))
                if found:
                    feature.setdefault(part, {})[kind] = list(found)
    return data


def wrong_questions(data: dict, shared: set[str]) -> list[str]:
    """What the questions of the graph leave out. shared: the names of the tests in Tests/Engines."""
    wrong, owners = [], collections.defaultdict(list)
    for feature in data['features']:
        for name, question in feature.get('questions', {}).items():
            owners[name].append(feature['id'])
            if not question:
                if name not in shared:
                    wrong.append(f'{name}: there is no Tests/Engines/{name}.py')
                continue
            if name in shared:
                wrong.append(f'{name}: Tests/Engines/{name}.py asks it, so it has no tests by hand here')
            if unknown := set(question) - {*ENGINE_KINDS, 'byHand', 'toShare', 'without', 'open'}:
                wrong.append(f'{name}: unknown {sorted(unknown)}')
            if len([why for why in ('byHand', 'toShare') if str(question.get(why, '')).strip()]) != 1:
                wrong.append(f'{name}: write it once for every engine in Tests/Engines, or say why that cannot be (byHand)')
            for kind in ENGINE_KINDS:
                given = [part for part in ('without', 'open') if question.get(part, {}).get(kind, '').strip()]
                if len(given) + bool(question.get(kind)) != 1:
                    wrong.append(f'{name}: {kind} needs its test, or a reason in without (no such feature) or in open (a hole), and one of them only')
    wrong += [f'{name}: belongs to {" and ".join(names)}; one keeps it, the others name it in alsoAsks' for name, names in owners.items() if len(names) > 1]
    wrong += [f'{name}: no feature asks it; add it to the questions of its feature' for name in sorted(shared - owners.keys())]
    for feature in data['features']:
        asked = [*feature.get('questions', {}), *feature.get('alsoAsks', [])]
        wrong += [f'{feature["id"]}: alsoAsks {name}, which no feature has' for name in feature.get('alsoAsks', []) if name not in owners]
        wrong += [f'{feature["id"]}: smokeQuestions has {name}, which the feature does not ask' for name in feature.get('smokeQuestions', []) if name not in asked]
        wrong += [f'{feature["id"]}: lists tests of {kind} in {part}; they follow from its questions' for part in ('tests', 'smoke')
                  for kind in ENGINE_KINDS if kind in feature.get(part, {})]
    return wrong


def question_count(data: dict) -> str:
    """How far the engines' tests are: shared, by hand, still to share, and holes."""
    every = [question for feature in data['features'] for question in feature.get('questions', {}).values()]
    asked = sum(bool(feature.get('questions')) for feature in data['features'])
    holes = sum(len(question.get('open', {})) for question in every)
    return (f'{len(every)} questions to the engines about {asked} features: {sum(not question for question in every)} written once for all, '
            f'{sum("byHand" in question for question in every)} by hand with a reason, {sum("toShare" in question for question in every)} still to be shared; '
            f'{holes} time(s) an engine is not asked yet.')
