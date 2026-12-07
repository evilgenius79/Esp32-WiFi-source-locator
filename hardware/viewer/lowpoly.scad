// A simplified, low-triangle version of the assembled holder. GitHub can show
// a small text-format STL right inside a README as a model you can turn, so
// viewer/build.py turns this into the block in the main README.
// Shapes are taken from the same dimensions as the real model.
include <../holder.scad>

module slab(x0, y0, z0, w, d, h) { translate([x0, y0, z0]) cube([w, d, h]); }

// The pieces sit half a millimetre apart rather than touching. That keeps them
// as separate simple shapes, which takes far fewer triangles than one merged solid.
g = 0.5;

cylinder(r = deck_r, h = deck_t, $fn = 16);                                             // hub floor
translate([0, 0, deck_t + g]) cylinder(d = col_od, h = z_pivot - deck_t - 5, $fn = 8);  // centre column
translate([0, 0, -handle_len]) cylinder(d = handle_d, h = handle_len - g, $fn = 8);     // handle

for (i = [0 : n_ant - 1]) at_antenna(i) {
  translate([0, r_back, z_axis + g]) rotate([90, 0, 90]) linear_extrude(ant_t + 1, center = true)   // antenna board
    polygon([[0, -ant_w_back / 2], [0, ant_w_back / 2], [ant_len, ant_w_front / 2], [ant_len, -ant_w_front / 2]]);
  for (side = [-1, 1])                                                                  // clamp, either side of the board
    slab(side > 0 ? ant_t / 2 + 1 : -ant_t / 2 - 1 - wall_t, r_back - grip_in, deck_t + g, wall_t, grip_in + toe, clamp_h - g);
}

placed_cradle() {
  difference() {                                                                        // cradle frame
    slab(-hw - 3, -hd - 3, 0, 2 * hw + 6, 2 * hd + 6, cr_t);
    for (s = [-1, 1]) slab(s > 0 ? 30 : -hw + 5, -hd + 5, -1, hw - 35, 2 * hd - 10, cr_t + 2);
  }
  for (sx = [-1, 1], sy = [-1, 1]) slab(sx > 0 ? hw - 9 : -hw - 3, sy > 0 ? hd - 9 : -hd - 3, cr_t + g, 12, 12, post_h - cr_t - g);   // corner posts
  slab(-tab_w / 2 + 4, -tab_d / 2 + 4, cr_t + tab_lift, tab_w - 8, tab_d - 8, tab_t);   // tablet
  if (gps_shelf) {
    slab(-hw - 3 - g - gps_w, -gps_d / 2, 0, gps_w, gps_d, cr_t);
    translate([-hw - 3 - gps_w / 2, 0, cr_t + g]) cylinder(d = 44, h = 12, $fn = 10);   // GPS antenna
  }
}
