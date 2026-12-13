use crate::contract::Refusal;

#[derive(Debug, Clone)]
pub enum TransportError {
    /// Nothing (or not enough) arrived within the port's timeout
    Timeout,
    Peripheral(String),
}

#[derive(Debug)]
pub enum ProtocolError {
    /// The port itself failed (could not write, device gone...)
    Transport(String),
    /// No (complete) reply within the timeout
    Timeout,
    /// What came back is not a valid reply (crc, length, wrong command...)
    BadReply(String),
    /// We did not send it: there is nothing to send, or it does not fit in a frame
    InvalidRequest(String),
    /// The bootloader understood the frame and said no
    Refused(Refusal),
}

impl From<TransportError> for ProtocolError {
    fn from(err: TransportError) -> ProtocolError {
        match err {
            TransportError::Timeout => ProtocolError::Timeout,
            TransportError::Peripheral(description) => ProtocolError::Transport(description),
        }
    }
}

impl std::fmt::Display for ProtocolError {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        match self {
            ProtocolError::Transport(msg) => write!(f, "serial port error: {msg}"),
            ProtocolError::Timeout => write!(f, "no complete reply within the timeout"),
            ProtocolError::BadReply(msg) => write!(f, "invalid reply: {msg}"),
            ProtocolError::InvalidRequest(msg) => write!(f, "invalid request: {msg}"),
            ProtocolError::Refused(refusal) => write!(f, "{refusal}"),
        }
    }
}
