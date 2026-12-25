# Keep the board identity outside the source tree. Fail closed on a mismatch.
set cable_file [file normalize [file join [file dirname [info script]] ../../.local/cable]]
proc check_cable {chain} {
    global cable_file
    if {[info exists ::env(UBA_JTAG_SERIAL)]} {
        set serial $::env(UBA_JTAG_SERIAL)
    } elseif {[file isfile $cable_file]} {
        set f [open $cable_file r]
        set serial [string trim [read $f]]
        close $f
    } else {
        error "Set UBA_JTAG_SERIAL to the expected cable serial number"
    }
    if {![regexp {^[A-Za-z0-9_-]+$} $serial] ||
        [regexp -all {xc7z020 \(idcode 23727093 } $chain] != 1 ||
        ![regexp [format {(^|[^[:alnum:]_-])%s($|[^[:alnum:]_-])} $serial] $chain]} {
        error "Unexpected cable or device"
    }
}
