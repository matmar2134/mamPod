#include "library/SmartRules.h"

namespace mampod {

bool isTextField(SmartField field) {
    switch (field) {
        case SmartField::Title:
        case SmartField::Artist:
        case SmartField::AlbumArtist:
        case SmartField::Album:
        case SmartField::Genre:
        case SmartField::Composer:
        case SmartField::Comment:
        case SmartField::Kind:
            return true;
        default:
            return false;
    }
}

bool isDateField(SmartField field) {
    return field == SmartField::DateAdded || field == SmartField::LastPlayed || field == SmartField::LastSkipped;
}

QList<SmartOp> smartOpsFor(SmartField field) {
    if (isTextField(field))
        return {SmartOp::Contains, SmartOp::DoesNotContain, SmartOp::Is, SmartOp::IsNot, SmartOp::StartsWith,
                SmartOp::EndsWith};
    if (isDateField(field))
        return {SmartOp::InTheLast, SmartOp::NotInTheLast, SmartOp::Is, SmartOp::IsNot, SmartOp::GreaterThan,
                SmartOp::LessThan, SmartOp::InRange};
    if (field == SmartField::Compilation || field == SmartField::Playlist) return {SmartOp::Is, SmartOp::IsNot};
    return {SmartOp::Is, SmartOp::IsNot, SmartOp::GreaterThan, SmartOp::LessThan, SmartOp::InRange};
}

}  // namespace mampod
