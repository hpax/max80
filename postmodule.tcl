set module   [lindex $quartus(args) 0]
set project  [lindex $quartus(args) 1]
set revision [lindex $quartus(args) 1]

set module_script "post_$module.tcl"

if [file exists $module_script] {
    project_open $project -revision $revision
    source $module_script
}
