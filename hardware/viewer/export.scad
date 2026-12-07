// Exports one piece of the assembled holder at a time for the 3D viewer.
// Run by viewer/build.py:  openscad -D 'part="none"' -D 'piece="hub"' ...
//
// Pieces on the hub are exported where they sit for antenna 0 (the viewer
// repeats them round the ring). Pieces on the cradle are exported in the
// cradle's own flat coordinates (the viewer applies the tilt).
include <../holder.scad>
piece = "none";

if (piece == "hub") hub();
if (piece == "handle") handle();
if (piece == "clamp") clamp_plate();
if (piece == "cradle") cradle();
if (piece == "latches") latches();
if (piece == "pcb" || piece == "copper" || piece == "sma" || piece == "plug") translate([0, r_back, z_axis]) ant_board($show = piece);
if (piece == "xiaopcb" || piece == "metal") xiao_mock($show = piece);
if (piece == "cable") lead(0, $show = piece);
if (piece == "tabbody") tab5_mock($show = piece);
if (piece == "gpstop" || piece == "gpsbase") gps_mock($show = piece);

echo(n_ant = n_ant, r_back = r_back, ant_len = ant_len, ant_w_back = ant_w_back, ant_t = ant_t, z_axis = z_axis,
     z_pivot = z_pivot, tab_tilt = tab_tilt, tab_lift = tab_lift, screen_z = cr_t + tab_lift + tab_t,
     tab_w = tab_w, tab_d = tab_d, tab_t = tab_t, handle_len = handle_len);
