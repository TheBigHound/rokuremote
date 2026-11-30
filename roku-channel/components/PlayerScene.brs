sub init()
    m.video = m.top.findNode("video")
    m.message = m.top.findNode("message")
    m.video.observeField("state", "onState")
end sub

sub onRequest()
    request = m.top.request
    content = CreateObject("roSGNode", "ContentNode")
    content.url = request.url
    content.title = request.title
    ' Without a format the Roku guesses from the address.
    if request.format <> "" then content.streamFormat = request.format

    m.message.visible = false
    m.video.visible = true
    m.video.content = content
    m.video.control = "play"
    m.video.setFocus(true)
end sub

sub onState()
    state = m.video.state
    if state = "finished"
        m.top.finished = true
    else if state = "error"
        m.video.visible = false
        m.message.text = "This video could not be played." + Chr(10) + m.video.errorMsg
        m.message.visible = true
    end if
end sub

' Back leaves the channel; the Video node handles play, pause and seeking.
function onKeyEvent(key as String, press as Boolean) as Boolean
    if press and key = "back"
        m.video.control = "stop"
        m.top.finished = true
        return true
    end if
    return false
end function
