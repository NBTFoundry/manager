// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_SURFACES_HPP
#define NBT_DISPLAY_SURFACES_HPP

/* The LayerManager surfaces that are ours. Also read by the plugin: C++98, no library. */
namespace nbt {
namespace display {

/* The manager GUI's surface, and the one surface for the application it shows
 * (NBT_SURFACE, held by one application host at a time): unused by the
 * firmware (1280 is CarPlay's). */
static const int kManagerSurface = 1290;
static const int kAppSurface = 1291;
static const int kVolumeSurface = 1292;
/* The manager's own or its applications', not iDrive's or another program's. */
inline bool managersSurface(long id) {
    return id == kManagerSurface || id == kAppSurface || id == kVolumeSurface;
}

/* The panel of the one application that holds iDrive and has the manager
 * compose its surfaces (capability `panel`, bridge 1.17; NBT_PANEL, held by
 * one application host at a time): its picture, an overlay drawn over the
 * picture, and a surface over both while iDrive's favourites bar is previewed.
 * Also unused by the firmware. */
static const int kPanelOverlay = 1281;
static const int kPanelPicture = 1282;
static const int kPanelBar = 1283;

} // namespace display
} // namespace nbt

#endif
