until "New game" timeout 3000
gamepad 0
gamepad connect
run 5
gamepad A
run 3
gamepad A
until "Level: 1" timeout 3000
run 10
gamepad X
run 3
gamepad X
run 20
expect console "Press space"
gamepad A
run 3
gamepad A
run 20
gamepad Y
run 3
gamepad Y
run 20
expect console "Rest a turn"
gamepad A
run 3
gamepad A
run 30
gamepad START
run 3
gamepad START
run 20
expect console "Type a command"
gamepad B
run 3
gamepad B
run 20
quit
