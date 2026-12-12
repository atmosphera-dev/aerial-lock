pragma Singleton
import QtQuick

QtObject {
    function fontFile(relativePath: string): url {
        return Qt.resolvedUrl("../../Themes/fonts/" + relativePath)
    }
}
