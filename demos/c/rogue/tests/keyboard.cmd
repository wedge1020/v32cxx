until "New game" timeout 3000
gamepad 0
gamepad connect
run 5
kbd key enter
until "Level: 1" timeout 3000
run 10
gamepad B
run 3
gamepad B
run 10
expect console "Quaff a potion"
kbd type "q"
run 30
run 30
kbd key esc
run 30
gamepad X
run 3
gamepad X
run 20
expect console "Press space"
kbd key enter
run 30
gamepad Y
run 3
gamepad Y
run 10
expect console "Rest a turn"
kbd key down
run 3
kbd key down
run 3
kbd key enter
run 60
kbd type "Q"
run 30
expect console "Really quit?"
kbd type "y"
run 300
kbd key enter
run 300
expect console "title screen"
kbd key enter
until "New game" timeout 3000
run 5
kbd key down
run 3
kbd key down
run 3
kbd key enter
run 20
expect console "Page 1 of 4"
kbd key right
run 3
kbd key right
run 3
kbd key right
run 20
expect console "Page 4 of 4"
kbd key esc
run 20
expect console "New game"
quit
