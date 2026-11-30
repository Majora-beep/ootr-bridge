Scriptname OoTBridgeRemarkSay Hidden
{The OoT Bridge's voiced NPC remarks (src/outfit_look.inl): OoTBridgeSkyrim.dll calls Speak to make an NPC say one of
OoTBridgeRemarks.esp's topics through Skyrim's own dialogue (voice, lip sync, head tracking).}

Function Speak(ObjectReference akSpeaker, Topic akTopic) global
	if akSpeaker && akTopic
		akSpeaker.Say(akTopic)
	endif
EndFunction
