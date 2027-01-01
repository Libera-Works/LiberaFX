# Generated from Editor/Assets/Package/Blocks.json by Tools/Write-PackageBlocks.py. DO NOT EDIT.
# The places of the fields in a package's binary blocks, for a smoke that changes a package before it plays it. Load it with
# preload("res://package_blocks.generated.gd").
extends RefCounted

const HEADER_BYTES := 32
const ENTRY_BYTES := 16
# LFGE: its records, each with the number of its table and the offsets of its fields.
const LFGE := {
	"magic": "LFGE", "version": 1,
	"records": {
		"GpuScope": [0, {"containers": 0, "programs": 8, "fluids2D": 16, "fluids3D": 24, "generatedDrawBindings": 32, "ancestorProducers": 40, "parentScopes": 48}],
		"GpuContainer": [1, {"id": 0}],
		"GpuProgram": [2, {"nodeId": 0, "metadata": 16, "registerKernels": 24, "resourceAssetPaths": 32, "generatedResources": 40, "rendererBindings": 48, "topologyDraws": 56, "fieldSource": 64, "particleFields": 72, "pointSetPublishes": 80, "eventSpawn": 88}],
		"GpuMetadata": [3, {"spawnRate": 0, "programId": 8, "contentHash": 12, "capacity": 16, "particleStride": 20, "hasSpawnRate": 24, "dynamicSpawnRate": 28, "kernels": 32, "flow": 40, "resources": 48, "constraints": 56}],
		"GpuKernel": [4, {"id": 0, "stage": 4, "packet": 8, "operators": 16, "operatorPacks": 24}],
		"GpuKernelInfo": [5, {"id": 0, "stage": 4, "dispatchGroupsX": 8}],
		"GpuFlowStep": [6, {"id": 0, "kind": 4, "kernelId": 8}],
		"GpuResource": [7, {"id": 0, "kind": 4, "slot": 8}],
		"GpuResourcePath": [8, {"id": 0, "path": 4}],
		"GpuGeneratedResource": [9, {"id": 0, "producerNodeId": 4, "outputId": 20}],
		"GpuConstraint": [10, {"iterations": 0, "substeps": 4, "compliance": 8, "bendCompliance": 12, "damping": 16, "breakStretch": 20, "collideRadius": 24, "collideFriction": 28, "shapes": 32, "idOffset": 40, "prevOffset": 44, "linkOffset": 48, "restOffset": 52, "invMassOffset": 56, "restScaleOffset": 60, "tensionOffset": 64}],
		"GpuConstraintShape": [11, {"values": 0}],
		"GpuRenderer": [12, {"sizeScale": 0, "flowId": 8, "kind": 12, "material": 16, "proceduralMaterial": 20, "proceduralTexture": 36, "proceduralModel": 52, "materials": 68, "textures": 76, "inputs": 84, "frameBlend": 92, "sortMode": 96, "sortMethod": 100, "sortResolution": 104, "viewDependent": 108, "animationOffset": 112, "spriteAnimation": 116, "softParticles": 124, "renderGraph": 132, "materialParameters": 140, "target": 148, "bounds": 156, "metaball": 164, "decal": 172, "light": 180, "model": 188}],
		"GpuTopologyDraw": [13, {"nodeId": 0, "rule": 16, "trailPoints": 20, "maxAge": 24, "maxSegment": 28, "tailWidth": 32, "tailAlpha": 36, "minDistance": 40, "subdivisions": 44, "curve": 48, "center": 52, "width": 64, "tint": 68, "cameraFacing": 84, "crossRibbon": 88, "up": 92, "uvMode": 104, "uvParams": 108, "sizeScale": 124, "material": 128, "proceduralMaterial": 132, "materials": 148, "textures": 156, "inputs": 164, "radius": 172, "surface": 176, "maxNeighbors": 180, "maxDistance": 184, "metric": 188, "falloff": 192, "aggregate": 196, "passes": 200, "blendWeight": 204, "includeSelf": 208, "filterLength": 212, "maxLength": 216, "exposureCompensation": 220, "custom": 224, "pointValues": 232, "drawMatrixRowNodeIds": 240, "lookNodeIds": 304, "direct": 336, "target": 340, "renderGraph": 348, "bounds": 356, "publishOnly": 364, "links": 368, "constraint": 372, "group": 376, "loop": 380, "viewDependent": 384}],
		"GpuPointValue": [14, {"slot": 0, "type": 4}],
		"GpuCustomTopology": [15, {"packet": 0, "stride": 8, "linkTo": 12, "width": 16, "color": 20, "wrap": 24, "inputs": 28, "operators": 36, "operatorPacks": 44}],
		"GpuRenderGraph": [16, {"packet": 0, "stride": 8, "outputs": 12, "operators": 20, "operatorPacks": 28}],
		"GpuRenderOutput": [17, {"id": 0, "offset": 4, "width": 8}],
		"GpuOperator": [18, {"op": 0, "name": 4}],
		"GpuOperatorPack": [19, {"id": 0, "table": 4, "version": 8, "source": 12}],
		"GpuSpriteAnimation": [20, {"partCount": 0, "library": 4, "values": 20}],
		"GpuSoftParticles": [21, {"distance": 0, "cameraFadeStart": 8, "cameraFadeLength": 16}],
		"GpuMaterialParameter": [22, {"name": 0, "channel": 4, "values": 8, "offset": 24}],
		"GpuMetaball": [23, {"isoLevel": 0, "voxelSize": 8, "maxGridResolution": 16}],
		"GpuDecal": [24, {"maxAngle": 0}],
		"GpuLight": [25, {"lightType": 0, "maxLights": 4}],
		"GpuModel": [26, {"assetPath": 0, "materials": 4, "textures": 12, "inputs": 20}],
		"GpuMaterial": [27, {"slot": 0, "path": 4}],
		"GpuTexture": [28, {"name": 0, "slot": 4, "path": 8, "association": 12, "index": 16}],
		"GpuInput": [29, {"defaults": 0, "id": 32, "width": 36, "sourceNodeId": 40, "sourceComponent": 56, "materialParameter": 60}],
		"GpuInputParameter": [30, {"name": 0, "kind": 4, "slot": 8, "association": 12, "index": 16}],
		"GpuTarget": [31, {"kind": 0, "slot": 4, "blend": 8, "group": 12, "order": 16, "levels": 20}],
		"GpuBounds": [32, {"padding": 0, "center": 8, "extent": 32, "mode": 56}],
		"GpuParticleField": [33, {"boxMin": 0, "cell": 24, "field": 32, "dims": 36, "channel": 48, "customOffset": 52, "customWidth": 56}],
		"GpuPointSetPublish": [34, {"set": 0, "topology": 4, "points": 8, "primitives": 12, "events": 16, "values": 20, "names": 28}],
		"GpuPublishedValue": [35, {"slot": 0}],
		"GpuEventSpawn": [36, {"set": 0, "perEvent": 4}],
		"GpuFluid2D": [37, {"nodeId": 0, "settings": 16, "look": 24, "pushedBy": 32, "stepOrder": 36, "inLoop": 40, "automaticPlane": 44, "fieldGrid": 48, "texture": 56}],
		"GpuFluid2DSettings": [38, {"width": 0, "height": 4, "domainWidth": 8, "domainHeight": 12, "pressureIterations": 16, "maximumStep": 20, "maximumSubsteps": 24, "velocityDissipation": 28, "densityDissipation": 32, "sourceEnabled": 36, "sourceSetsSpeed": 40, "sourceX": 44, "sourceY": 48, "sourceRadius": 52, "sourceDensity": 56, "sourceVelocityX": 60, "sourceVelocityY": 64, "buoyancy": 68, "vorticity": 72, "model": 76, "gravity": 80, "initialWaterDepth": 84, "maximumWaterSpeed": 88, "fuelBurnRate": 92, "ignitionTemperature": 96, "heatYield": 100, "coolingRate": 104, "sourceTemperature": 108, "forces": 112, "colorR": 120, "colorG": 124, "colorB": 128, "colorA": 132, "exposureCompensation": 136, "fieldDepth": 140}],
		"GpuFluidLook": [39, {"sizeScale": 0, "material": 8}],
		"GpuFluid3D": [40, {"nodeId": 0, "settings": 16, "pushedBy": 24, "stepOrder": 28, "inLoop": 32, "fieldSource": 36, "fieldGrid": 44, "surfaceEvents": 52}],
		"GpuFieldSource": [41, {"cell": 0, "tags": 8, "slots": 16}],
		"GpuFluid3DSettings": [42, {"model": 0, "width": 4, "height": 8, "depth": 12, "domainWidth": 16, "domainHeight": 20, "domainDepth": 24, "pressureIterations": 28, "maximumStep": 32, "maximumSubsteps": 36, "velocityDissipation": 40, "densityDissipation": 44, "buoyancy": 48, "vorticity": 52, "sourceEnabled": 56, "sourceSetsSpeed": 60, "sourceSeconds": 64, "sourceX": 68, "sourceY": 72, "sourceZ": 76, "sourceRadius": 80, "sourceAmount": 84, "sourceVelocityX": 88, "sourceVelocityY": 92, "sourceVelocityZ": 96, "fuelBurnRate": 100, "ignitionTemperature": 104, "heatYield": 108, "coolingRate": 112, "sourceTemperature": 116, "gravity": 120, "initialWaterLevel": 124, "maximumWaterSpeed": 128, "colorR": 132, "colorG": 136, "colorB": 140, "colorA": 144, "absorption": 148, "marchSteps": 152, "emission": 156, "foam": 160, "exposureCompensation": 164, "publishThreshold": 168, "forces": 172, "light": 180}],
		"GpuFluidLight": [43, {"source": 0, "detail": 4, "directionX": 8, "directionY": 12, "directionZ": 16, "colorR": 20, "colorG": 24, "colorB": 28, "strength": 32, "ambientR": 36, "ambientG": 40, "ambientB": 44, "shadowStrength": 48, "shadowR": 52, "shadowG": 56, "shadowB": 60, "through": 64, "smokeR": 68, "smokeG": 72, "smokeB": 76, "fireStrength": 80, "fireReach": 84}],
		"GpuForce": [44, {"id": 0, "inputA": 16, "inputB": 32, "kind": 48, "x": 52, "y": 56, "z": 60, "strength": 64, "frequency": 68, "seed": 72, "octaves": 76, "roughness": 80, "animationSpeed": 84}],
		"GpuFluidGrid": [45, {"tags": 0, "factor": 8, "dims": 12}],
		"GpuSurfaceEvents": [46, {"set": 0, "points": 4, "amount": 8, "fromSpeed": 12}],
		"GpuTag": [47, {"tag": 0}],
		"GpuGeneratedDrawBinding": [48, {"nodeId": 0, "producerNodeId": 16, "slot": 32, "name": 36, "outputId": 40, "mainTexture": 44}],
		"GpuAncestorProducer": [49, {"nodeId": 0, "containerId": 16, "kind": 32}],
		"GpuParentScope": [50, {"id": 0}],
	},
}
# LFDR: its records, each with the number of its table and the offsets of its fields.
const LFDR := {
	"magic": "LFDR", "version": 1,
	"records": {
		"DrawScope": [0, {"renderView": 0, "sortGroups": 4, "nodes": 12, "renderers": 20, "levels": 28, "procedural": 36, "drawTransforms": 44, "emitterTransforms": 52, "discontinuity": 60, "burstTriggers": 68, "spawnRates": 76, "birthSpread": 84, "ownerDrawRows": 92, "featureLevels": 100, "checkedRenderers": 108, "simulationStops": 116, "budget": 124, "gameTags": 132, "defaultQualityTier": 140}],
		"DrawSortGroup": [1, {"globalOrder": 0}],
		"DrawNode": [2, {"size": 0, "nodeId": 8, "kind": 24, "text": 28, "assetPath": 32, "materials": 36, "textures": 44, "inputs": 52}],
		"DrawRenderer": [3, {"drawScale": 0, "isoLevel": 8, "voxelSize": 16, "maxAngle": 24, "nodeId": 32, "systemNodeId": 48, "kind": 64, "material": 68, "assetPath": 72, "target": 76, "bounds": 84, "drawMatrix": 92, "sourceDrawMatrix": 156, "proceduralTexture": 220, "proceduralMaterial": 236, "proceduralModel": 252, "sortMode": 268, "sortMethod": 272, "sortResolution": 276, "viewDependent": 280, "frameBlend": 284, "renderGraph": 288, "gpuRenderGraph": 296, "gpuRenderFallback": 304, "materialParameters": 308, "animationOffset": 316, "spriteAnimation": 320, "softParticles": 328, "materials": 336, "textures": 344, "inputs": 352, "materialCustomSlots": 360, "model": 368, "ribbon": 376, "maxGridResolution": 384, "lightType": 388, "maxLights": 392, "depthTest": 396, "renderer": 400, "typeId": 404, "values": 420}],
		"DrawGpuRenderGraph": [4, {"sizeConstant": 0, "packet": 16, "stride": 24, "outputs": 28, "operators": 36, "operatorPacks": 44, "cpuInputs": 52, "positionSource": 60, "boundsFallback": 64, "sizeSource": 68}],
		"DrawRenderOutput": [5, {"id": 0, "offset": 4, "width": 8}],
		"DrawOperator": [6, {"op": 0, "name": 4}],
		"DrawOperatorPack": [7, {"id": 0, "table": 4, "version": 8, "source": 12}],
		"DrawCpuValue": [8, {"source": 0, "index": 4, "offset": 8, "width": 12}],
		"DrawMaterialParameter": [9, {"name": 0, "channel": 4, "values": 8, "offset": 24}],
		"DrawSpriteAnimation": [10, {"partCount": 0, "library": 4, "values": 20}],
		"DrawSoftParticles": [11, {"distance": 0, "cameraFadeStart": 8, "cameraFadeLength": 16}],
		"DrawCustomSlot": [12, {"slot": 0}],
		"DrawModel": [13, {"assetPath": 0, "materials": 4, "textures": 12, "inputs": 20}],
		"DrawValue": [14, {"id": 0, "type": 4, "numbers": 8, "text": 16}],
		"DrawRibbon": [15, {"maxAge": 0, "maxLength": 8, "minDistance": 16, "sourceKind": 24, "sourceNodeId": 28, "field": 44, "pointSet": 48, "ribbonMode": 52, "loop": 56, "capacity": 60, "facing": 64, "uvMode": 68, "repeatLength": 72, "headLength": 76, "tailLength": 80, "headRatio": 84, "tailRatio": 88, "headU": 92, "tailU": 96, "up": 100, "points": 112, "topology": 120}],
		"DrawRibbonPoint": [16, {"position": 0, "width": 12, "color": 16}],
		"DrawTopology": [17, {"maxAge": 0, "rule": 8, "trailPoints": 12, "maxSegment": 16, "maxParticles": 20, "tailWidth": 24, "tailAlpha": 28, "minDistance": 32, "subdivisions": 36, "curve": 40, "center": 44, "radius": 56, "maxNeighbors": 60, "maxDistance": 64, "metric": 68, "falloff": 72, "aggregate": 76, "passes": 80, "blendWeight": 84, "includeSelf": 88, "filterLength": 92, "maxLength": 96, "closed": 100, "tear": 104, "surface": 108, "program": 112}],
		"DrawMaterial": [18, {"slot": 0, "path": 4}],
		"DrawTexture": [19, {"name": 0, "slot": 4, "path": 8, "association": 12, "index": 16}],
		"DrawInput": [20, {"defaults": 0, "id": 32, "width": 36, "sourceNodeId": 40, "sourceComponent": 56, "materialParameter": 60}],
		"DrawInputParameter": [21, {"name": 0, "kind": 4, "slot": 8, "association": 12, "index": 16}],
		"DrawTarget": [22, {"kind": 0, "slot": 4, "blend": 8, "group": 12, "order": 16, "levels": 20}],
		"DrawBounds": [23, {"padding": 0, "center": 8, "extent": 32, "mode": 56}],
		"DrawProcedural": [24, {"nodeId": 0, "kind": 16, "name": 20, "definition": 24, "inputs": 32, "pointSets": 40, "textures": 48, "animation": 56, "path": 72, "offAt": 76}],
		"DrawProceduralInput": [25, {"defaults": 0, "id": 32, "width": 36, "sourceNodeId": 40, "sourceComponent": 56, "step": 60, "block": 64, "row": 68, "lanes": 72}],
		"DrawPointSet": [26, {"index": 0, "name": 4}],
		"DrawProceduralTexture": [27, {"slot": 0, "producerNodeId": 4, "output": 20}],
		"DrawLevels": [28, {"hysteresis": 0, "transition": 8, "defaultTier": 16, "tiers": 20, "entries": 28}],
		"DrawTier": [29, {"bands": 0}],
		"DrawLevelEntry": [30, {"all": 0, "bands": 4, "offAt": 44}],
		"DrawMatrixBinding": [31, {"nodeId": 0, "rows": 16}],
		"DrawDiscontinuity": [32, {"nodeId": 0, "rows": 16}],
		"DrawBurstTrigger": [33, {"nodeId": 0, "countNodeId": 16, "valueNodeId": 32}],
		"DrawSpawnRate": [34, {"nodeId": 0, "sourceNodeId": 16, "sourceComponent": 32}],
		"DrawBirthSpread": [35, {"node": 0, "rows": 16, "rates": 80}],
		"DrawRate": [36, {"node": 0}],
		"DrawMatrix": [37, {"rows": 0}],
		"DrawFeatureLevel": [38, {"renderer": 0, "level": 4}],
		"DrawCheckedRenderer": [39, {"renderer": 0}],
		"DrawStop": [40, {"kind": 0, "container": 4, "system": 20, "tiers": 36, "offAt": 40}],
		"DrawBudget": [41, {"group": 0, "priority": 4, "whenOver": 8}],
		"DrawGameTag": [42, {"tag": 0}],
	},
}
# LFGI: its records, each with the number of its table and the offsets of its fields.
const LFGI := {
	"magic": "LFGI", "version": 1,
	"records": {
		"GlobalList": [0, {"globals": 0}],
		"GlobalListEntry": [1, {"initial": 0, "id": 128, "name": 144, "kind": 148, "type": 152}],
	},
}
# LFSH: its records, each with the number of its table and the offsets of its fields.
const LFSH := {
	"magic": "LFSH", "version": 1,
	"records": {
		"ShaderList": [0, {"shipped": 0, "table": 4, "simulate": 8, "files": 16, "packs": 24}],
		"ShaderListFile": [1, {"path": 0}],
		"ShaderListPack": [2, {"id": 0, "version": 4, "source": 8, "operators": 12}],
		"ShaderListOperator": [3, {"op": 0, "id": 4, "typePolicy": 8, "inputs": 12}],
		"ShaderListInput": [4, {"id": 0, "type": 4}],
	},
}


# Where `field` of each record stands in all blocks of this kind that the package has.
static func places(package: PackedByteArray, block: Dictionary, record: String, field: String) -> PackedInt64Array:
	var found := PackedInt64Array()
	var entry: Array = block.records[record]
	for start in starts(package, block):
		for table in package.decode_u32(start + 12):
			var at := start + HEADER_BYTES + table * ENTRY_BYTES
			if package.decode_u32(at) != entry[0]:
				continue
			for index in package.decode_u32(at + 8):
				found.append(start + package.decode_u32(at + 12) + index * package.decode_u32(at + 4) + entry[1][field])
	return found


# Writes another text of the same length over each name in `field`, and returns how many there were. Records can share a name.
static func rename(package: PackedByteArray, block: Dictionary, record: String, field: String, text: String) -> int:
	var changed := 0
	var other := text.to_utf8_buffer()
	for start in starts(package, block):
		var bytes := package.slice(start, start + package.decode_u32(start + 8))
		for place in places(bytes, block, record, field):
			var at := start + package.decode_u32(start + 16) + bytes.decode_u32(place)
			if package[at + other.size()] != 0 or package.slice(at, at + other.size()).has(0):
				push_error("%s.%s has another length than '%s'" % [record, field, text])
				return 0
			for index in other.size():
				package[at + index] = other[index]
			changed += 1
	return changed


static func starts(package: PackedByteArray, block: Dictionary) -> PackedInt64Array:
	var found := PackedInt64Array()
	var magic: PackedByteArray = block.magic.to_ascii_buffer()
	var at := package.find(magic[0])
	while at >= 0 and at + HEADER_BYTES <= package.size():
		if package.slice(at, at + 4) == magic and package.decode_u32(at + 4) == block.version and package.decode_u32(at + 8) <= package.size() - at:
			found.append(at)
			at += package.decode_u32(at + 8) - 1
		at = package.find(magic[0], at + 1)
	return found
