until "New game" timeout 3000
gamepad 0
gamepad connect
run 5
gamepad A
run 3
gamepad A
until "Level: 1" timeout 3000
run 10
gamepad START
run 3
gamepad START
run 20
expect console "Type a command"
kbd type "i"
run 30
expect console "Press space"
quit
