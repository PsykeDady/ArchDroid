set breakpoint pending on
break _ZNK4KWin10EglDisplay19importDmaBufAsImageERKNS_16DmaBufAttributesE
run
info registers x1
x/24wx $x1
finish
p/x (unsigned int)eglGetError()
bt 6
