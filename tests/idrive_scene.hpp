// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_TESTS_IDRIVE_SCENE_HPP
#define NBT_TESTS_IDRIVE_SCENE_HPP
/* A drive with the whole plugin and the whole capture shim, as built for the car, in a scripted
 * iDrive: its screens and what it does with the plugin's events (docs/head-unit-interfaces.md),
 * the controller, the car data, the manager's menu and two applications. What the driver sees is
 * written down: each change of the panel, in order. Time is the test's own. */
#include <stdint.h>
#include <string>
#include <vector>

namespace scene {

/* iDrive's screens. Blank, Parent and Popup are the plugin's own, empty ones. */
enum Place { Own, Blank, Parent, Popup, Camera, Call };
enum Key { Menu = 0, Back = 1 };

void start(); // iDrive, the plugin and the shim; ten seconds into the drive
void end();   // iDrive stops: the plugin's onFinalize
uint64_t now();
void run(unsigned ms);

// What the panel shows, and every change of it since the last call, as "idrive gauges idrive":
// idrive, empty, camera, call, menu, or an application's name.
std::string panel();
std::string seen();
/* When the panel last became what it is. */
uint64_t since();

// The car and the driver.
void reverse(bool on);          // the gear, and iDrive's camera with it
void parkingView(bool on);      // park assist's view alone
void sensors(bool on);          // the parking sensors, iDrive's screen as it was
void call(bool on);             // a phone call, iDrive's call screen with it
void comesBackToOurs(bool on);  // after a car screen: iDrive back where it was, else its own
void frozen(bool on);           // iDrive answers nothing
void ignores(unsigned event);   // this event moves it only from the plugin's own popup
void popupTakes(unsigned ms);   // to show that popup
void slips();                   // iDrive leaves the empty state for the one under it
bool key(Key which, bool down); // the controller's; true: iDrive got it
bool push();                    // the knob; true: iDrive got it
void phone();                   // it opens App Manager
void entry();                   // App Manager selected in iDrive
void closeMenu();               // the driver closes the menu
void menuStartsIn(unsigned ms); // its process, until it runs
void play(const char *app);     // an application started on the menu's panel
void stopPlaying();
void notesIn(unsigned ms); // the menu names the one it paused this long after

// An application that holds iDrive itself (Android Auto, Gauges).
void open(const char *app);
void letGo(const char *app);                  // it ends, or leaves the screen by itself
bool told(const char *app, const char *word); // the last answer it got: "held" or "aside"

void showLog();    // the plugin's debug log, to standard error
unsigned opened(); // times the launcher was asked to open the menu
unsigned errors(); // the plugin's lines in the system log

} // namespace scene
#endif
