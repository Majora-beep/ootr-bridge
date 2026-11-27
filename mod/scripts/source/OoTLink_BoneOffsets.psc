Scriptname OoTLink_BoneOffsets extends ActiveMagicEffect
{Runs from the Hylian race's constant ability. (Link's proportions now come from the race's own skeleton,
which has offset nodes; this script no longer moves bones.)
1. Cleanup: an early test version added NiOverride bone position offsets under the key "OoTLink". NiOverride
   (RaceMenu) stores those in the save and re-applies them on load, which doubles every proportion offset on top
   of the race skeleton (shoulders pushed in front of the chest). They are removed here, once per load, only
   when RaceMenu's NiOverride plugin ("skee") is present.
2. Head-part safeguard: when an actor becomes Hylian, Skyrim currently assigns no head parts for the race,
   so this gives the actor Link's face (with lashes and teeth as extra parts), eyes, brows and hair.}

Actor target

HeadPart Function LinkPart(int id)
	return Game.GetFormFromFile(id, "OoTLink.esp") as HeadPart
EndFunction

Event OnEffectStart(Actor akTarget, Actor akCaster)
	target = akTarget
	RegisterForSingleUpdate(1.5)
EndEvent

string[] Function OffsetNodes()
	string[] n = new string[52]
	n[0] = "NPC Head [Head]"
	n[1] = "NPC Neck [Neck]"
	n[2] = "NPC Pelvis [Pelv]"
	n[3] = "NPC Spine [Spn0]"
	n[4] = "NPC Spine1 [Spn1]"
	n[5] = "NPC Spine2 [Spn2]"
	n[6] = "NPC L Clavicle [LClv]"
	n[7] = "NPC R Clavicle [RClv]"
	n[8] = "NPC L UpperArm [LUar]"
	n[9] = "NPC R UpperArm [RUar]"
	n[10] = "NPC L Forearm [LLar]"
	n[11] = "NPC R Forearm [RLar]"
	n[12] = "NPC L Hand [LHnd]"
	n[13] = "NPC R Hand [RHnd]"
	n[14] = "NPC L Thigh [LThg]"
	n[15] = "NPC R Thigh [RThg]"
	n[16] = "NPC L Calf [LClf]"
	n[17] = "NPC R Calf [RClf]"
	n[18] = "NPC L Foot [Lft ]"
	n[19] = "NPC R Foot [Rft ]"
	n[20] = "NPC L Toe0 [LToe]"
	n[21] = "NPC R Toe0 [RToe]"
	int i = 0
	int k = 22
	while i < 5
		int j = 0
		while j < 3
			n[k] = "NPC L Finger" + i + j + " [LF" + i + j + "]"
			n[k + 1] = "NPC R Finger" + i + j + " [RF" + i + j + "]"
			k += 2
			j += 1
		endwhile
		i += 1
	endwhile
	return n
EndFunction

int Function RemoveOldOffsets(Actor a)
	if SKSE.GetPluginVersion("skee") <= 0 && SKSE.GetPluginVersion("NiOverride") <= 0
		return 0
	endif
	string[] nodes = OffsetNodes()
	int removed = 0
	int i = 0
	while i < nodes.Length
		int s = 0
		while s < 2
			bool fem = s == 1
			if NiOverride.HasNodeTransformPosition(a, false, fem, nodes[i], "OoTLink")
				NiOverride.RemoveNodeTransformPosition(a, false, fem, nodes[i], "OoTLink")
				NiOverride.UpdateNodeTransform(a, false, fem, nodes[i])
				removed += 1
			endif
			if NiOverride.HasNodeTransformPosition(a, true, fem, nodes[i], "OoTLink")
				NiOverride.RemoveNodeTransformPosition(a, true, fem, nodes[i], "OoTLink")
				NiOverride.UpdateNodeTransform(a, true, fem, nodes[i])
				removed += 1
			endif
			s += 1
		endwhile
		i += 1
	endwhile
	return removed
EndFunction

Event OnUpdate()
	Actor a = target
	if !a
		return
	endif
	int removed = RemoveOldOffsets(a)
	Debug.Trace("[OoTLink] removed " + removed + " stale NiOverride bone offsets from " + a)
	if a.GetActorBase().GetIndexOfHeadPartByType(1) < 0
		a.ChangeHeadPart(LinkPart(0x803))
		a.ChangeHeadPart(LinkPart(0x805))
		a.ChangeHeadPart(LinkPart(0x806))
		a.ChangeHeadPart(LinkPart(0x807))
		a.QueueNiNodeUpdate()
		Debug.Trace("[OoTLink] assigned Link's head parts to " + a + " (" + a.GetActorBase().GetNumHeadParts() + " parts)")
	endif
EndEvent
