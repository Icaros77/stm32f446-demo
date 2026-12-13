use crate::contract::ReplyStatus;

/// What the bootloader answered: the command it answers (without the reply bit), the
/// status, and the data that follows the status byte (empty for most commands).
#[derive(Debug, Clone, Eq, PartialEq)]
pub struct Reply {
    pub cmd: u8,
    pub status: ReplyStatus,
    pub data: Vec<u8>,
}
