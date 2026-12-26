import QtQuick
import QtQuick.Controls

// The text of the app. Names of sensors, devices and automations and the
// messages of servers come from outside: none of it is read as HTML, which
// could load pictures or look like something else.
Label { textFormat: Text.PlainText }
