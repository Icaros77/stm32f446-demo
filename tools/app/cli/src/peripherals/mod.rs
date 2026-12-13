use std::time::Duration;

mod uart;

use crate::transport::TransportError;
pub(crate) use uart::{BaudRate, Uart};

pub enum PeripheralError {
    Read {
        bytes_read: usize,
        description: String,
    },
    Write {
        bytes_written: usize,
        description: String,
    },
    Timeout {
        timeout: Duration,
        description: String,
    },
    Io {
        kind: String,
        description: String,
    },
    Unexpected {
        description: String,
    },
}

impl From<PeripheralError> for TransportError {
    fn from(e: PeripheralError) -> TransportError {
        match e {
            PeripheralError::Read {
                bytes_read,
                description,
            } => TransportError::Peripheral(format!(
                "Failed read op on peripheral: {description}. Bytes read: {bytes_read}"
            )),
            PeripheralError::Write {
                bytes_written,
                description,
            } => TransportError::Peripheral(format!(
                "Failed write op on peripheral: {description}. Bytes written: {bytes_written}"
            )),
            PeripheralError::Timeout { .. } => TransportError::Timeout,
            PeripheralError::Io { kind, description } => {
                TransportError::Peripheral(format!("IO error: {kind}, {description}"))
            }
            PeripheralError::Unexpected { description } => {
                TransportError::Peripheral(format!("Unexpected error: {description}"))
            }
        }
    }
}

pub trait Peripheral: std::fmt::Debug {
    fn read(&self, buf: &mut [u8]) -> Result<usize, PeripheralError>;

    fn read_exact(&self, buf: &mut [u8]) -> Result<(), PeripheralError>;

    fn write(&self, buf: &[u8]) -> Result<usize, PeripheralError>;

    /// Wait until everything handed to `write` has left the port
    fn flush(&self) -> Result<(), PeripheralError>;

    /// Timeout of every following read
    fn set_timeout(&self, timeout: Duration) -> Result<(), PeripheralError>;

    /// Drop what has been received and not read yet
    fn clear_input(&self) -> Result<(), PeripheralError>;
}
