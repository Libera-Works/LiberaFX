"""The local CI (#313, docs/design/local-ci.md): the logic behind Tools/LocalCi.py. store: the queue on disk. git: candidates and the
batch branch. build: one warm build per engine. tests: one call of Select-Tests. isolate: who caused a failure. landing: green
candidates and the batch branch. runner: the loop."""
