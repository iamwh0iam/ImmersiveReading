Scriptname immersivereading_books extends Quest

Function RegisterIREvents()
    RegisterForModEvent("IR_VRIK_OpenFingers", "OnOpenFingers")
    RegisterForModEvent("IR_VRIK_CloseFingers", "OnCloseFingers")
    RegisterForModEvent("IR_VRIK_RestoreFingers", "OnRestoreFingers")
    RegisterForModEvent("IR_EnableBook", "OnEnableBook")
    RegisterForModEvent("IR_DisableBook", "OnDisableBook")
EndFunction

Float[] Function BuildDefaultRange()
    Float[] values = new Float[10]

    Int i = 0
    while i < 10
        values[i] = 1.0
        i += 1
    endwhile

    return values
EndFunction

Float[] Function ParseRange(String csv)
    Float[] values = BuildDefaultRange()

    if csv == ""
        return values
    endif

    String[] tokens = StringUtil.Split(csv, ",")

    if tokens.Length < 10
        return values
    endif

    Int i = 0
    while i < 10
        values[i] = tokens[i] as Float
        i += 1
    endwhile

    return values
EndFunction

Function SetFingerRange(Bool isLeft, Float[] values)
    if isLeft
        VRIK.VrikSetLeftFingerRange( \
            values[0], values[1], values[2], values[3], values[4], \
            values[5], values[6], values[7], values[8], values[9])
    else
        VRIK.VrikSetRightFingerRange( \
            values[0], values[1], values[2], values[3], values[4], \
            values[5], values[6], values[7], values[8], values[9])
    endif
EndFunction

Event OnInit()
    RegisterIREvents()
EndEvent

Event OnPlayerLoadGame()
    RegisterIREvents()
EndEvent

Event OnOpenFingers(String eventName, String strArg, Float numArg, Form sender)
    Debug.Trace("IR: Papyrus OnOpenFingers received")

    Bool isLeft = (numArg as Int) == 1
    Float[] values = ParseRange(strArg)

    SetFingerRange(isLeft, values)
EndEvent

Event OnCloseFingers(String eventName, String strArg, Float numArg, Form sender)
    Debug.Trace("IR: Papyrus OnCloseFingers received")

    Bool isLeft = (numArg as Int) == 1
    Float[] values = ParseRange(strArg)

    SetFingerRange(isLeft, values)
EndEvent

Event OnRestoreFingers(String eventName, String strArg, Float numArg, Form sender)
    Debug.Trace("IR: Papyrus OnRestoreFingers received")

    Bool isLeft = (numArg as Int) == 1
    VRIK.VrikRestoreFingers(isLeft)
EndEvent

Event OnEnableBook(String eventName, String strArg, Float numArg, Form sender)
    Debug.Trace("IR: Papyrus OnEnableBook received")

    ObjectReference refr = sender as ObjectReference

    if refr
        refr.MoveTo(Game.GetPlayer(), 0.0, 0.0, 0.0)
        refr.Enable()
    endif
EndEvent

Event OnDisableBook(String eventName, String strArg, Float numArg, Form sender)
    Debug.Trace("IR: Papyrus OnDisableBook received")

    ObjectReference refr = sender as ObjectReference

    if refr
        refr.Disable()
    endif
EndEvent