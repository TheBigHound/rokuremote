' Roku Remote Player: plays the video Roku Remote names when it launches this
' channel (POST /launch/dev?url=...&title=...&format=...), and switches to a
' new one when asked again while running (POST /input/dev?url=...).

sub Main(args as Dynamic)
    screen = CreateObject("roSGScreen")
    port = CreateObject("roMessagePort")
    screen.SetMessagePort(port)

    input = CreateObject("roInput")
    input.SetMessagePort(port)

    scene = screen.CreateScene("PlayerScene")
    screen.Show()
    scene.ObserveField("finished", port)
    Play(scene, args)

    while true
        message = Wait(0, port)
        kind = Type(message)
        if kind = "roSGScreenEvent"
            if message.IsScreenClosed() then return
        else if kind = "roInputEvent"
            if message.IsInput() then Play(scene, message.GetInfo())
        else if kind = "roSGNodeEvent"
            if message.GetField() = "finished" and message.GetData() = true then return
        end if
    end while
end sub

' Hands the scene a video to play. Launched from the home screen there is no
' url, and the scene keeps showing how to send one.
sub Play(scene as Object, args as Dynamic)
    if Type(args) <> "roAssociativeArray" then return
    if args.url = invalid or args.url = "" then return

    request = { url: args.url, title: "", format: "" }
    if args.title <> invalid then request.title = args.title
    if args.format <> invalid then request.format = args.format
    scene.request = request
end sub
