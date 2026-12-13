until "New game" timeout 3000
run 5
kbd key down
run 3
kbd key down
run 3
kbd key enter
run 10
kbd key right
run 3
kbd key right
run 10
expect console "Page 3 of 4"
expect console "KEYBOARD"
kbd key esc
run 10
kbd key down
run 3
kbd key enter
until "Level: 1" timeout 3000
run 10
kbd type "c"
run 30
kbd type "d"
run 30
kbd type "Twang\n"
until "Twang" timeout 300
run 60
kbd type "S"
run 30
kbd key enter
run 300
kbd key enter
run 60
expect console "1 of 4 saved-game"
kbd key enter
run 20
kbd key enter
until "Level: 1" timeout 3000
run 10
expect console "File name: rogue.sv1"
quit
