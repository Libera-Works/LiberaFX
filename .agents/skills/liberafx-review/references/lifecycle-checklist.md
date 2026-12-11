# Data Ownership, Identity, and Lifecycle Checklist

## Ownership

For each important object/resource, record:
- creator
- owner
- mutators
- readers/consumers
- destruction authority
- synchronization mechanism
- lifetime boundary

Look for shared ownership without a protocol, hidden ownership transfer, and resources whose lifetime is shorter than their consumers.

## Identity

Distinguish:
- stable identity
- array/vector index
- transient slot
- GPU dispatch index
- serialized asset ID
- engine handle
- generation/version

Check whether identity survives:
- sorting and compaction
- pool/ring reuse
- particle death and respawn
- package reload
- engine object destruction
- asynchronous completion
- reset, replay, seek, and hot reload

A slot or index is not a stable identity unless the implementation proves it.

## Lifetime transitions

Trace create -> initialize -> publish -> read/write -> invalidate -> destroy -> reuse.

Check:
- partial initialization and rollback
- duplicate destruction
- stale references
- use-after-free
- generation validation
- dead partner behavior
- deferred GPU destruction
- frame-boundary cleanup
- engine shutdown/device loss
- editor/runtime handoff

## State consistency

- Are state transitions atomic or safely staged?
- Can observers see partially updated state?
- Are double buffers and swap points correct?
- Are snapshots/version stamps used where necessary?
- Is cache invalidation complete?
- Are serialized and runtime states distinguished?

## Failure modes

Test conceptually or with targeted tests:
- missing owner
- dead consumer
- stale ID
- reused slot
- interrupted initialization
- failed allocation
- delayed async callback
- engine shutdown during work
- malformed package
- resource reload while referenced

Report only reachable, evidence-backed defects as findings.
