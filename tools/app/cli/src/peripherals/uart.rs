use crate::peripherals::{Peripheral, PeripheralError};
use serialport::{ClearBuffer, SerialPort, TTYPort};
use std::cell::RefCell;
use std::io::{Read, Write};
use std::time::Duration;


#[derive(Debug, Clone)]
pub(crate) enum UartError {
    Init(String),
    Io(String),
    TimedOut(String),
    BaudRate(String),
}

impl std::fmt::Display for UartError {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        write!(f, "Uart Error: ")?;
        
        match self {
            UartError::Init(msg) => write!(f, "{}", msg),
            UartError::BaudRate(msg) => write!(f, "{}", msg),
            UartError::Io(msg) => write!(f, "{}", msg),
            UartError::TimedOut(msg) => write!(f, "{}", msg),
        }
    }
}


impl From<std::io::Error> for UartError {
    fn from(err: std::io::Error) -> Self {

        match err.kind() {
            std::io::ErrorKind::TimedOut => Self::TimedOut(err.to_string()),
            _ => UartError::Io(err.to_string())
        }
    }
}


#[derive(Debug)]
pub(crate) struct BaudRate(usize);

impl BaudRate {
    pub fn new(baud: usize) -> BaudRate {
        BaudRate(baud)
    }
}

#[derive(Debug)]
pub(crate) struct Uart {
    port: RefCell<TTYPort>,
}

impl Uart {
    pub fn new(port: TTYPort) -> Self {
        Self {
            port: RefCell::new(port),
        }
    }

    pub fn from_path(path: &str, baud: BaudRate, timeout: Duration) -> Result<Self, UartError> {

        let port = serialport::new(path, baud.0 as u32)
            .timeout(timeout)
            .open_native()
            .map_err(|e| UartError::Init(e.to_string()))?;

        Ok(Self::new(port))
    }

    #[allow(unused)]
    pub fn baud_rate(&self) -> Result<BaudRate, UartError> {

        let baud = self.port
            .borrow()
            .baud_rate()
            .map_err(|e| UartError::BaudRate(e.to_string()))?;

        Ok(BaudRate::new(baud as usize))
    }

    pub fn timeout(&self) -> Duration {

       self.port
            .borrow()
            .timeout()
    }

    #[allow(unused)]
    pub fn path(&self) -> Option<String> {
        self.port.borrow().name()
    }


    /// Write is not guaranteed to be sync, so treat it as async
    /// Check the returned read byte and try again if necessary
    pub fn write(&self, payload: &[u8]) -> Result<usize, UartError> {
        Ok(self.port.borrow_mut().write(payload)?)
    }

    /// Read is not guaranteed to be sync, so treat it as async
    /// Check the returned read byte and try again if necessary
    pub fn read(&self, buf: &mut [u8]) -> Result<usize, UartError> {
        Ok(self.port.borrow_mut().read(buf)?)
    }

    pub fn read_exact(&self, buf: &mut [u8]) -> Result<(), UartError> {
        Ok(self.port.borrow_mut().read_exact(buf)?)
    }

    pub fn flush(&self) -> Result<(), UartError> {
        Ok(self.port.borrow_mut().flush()?)
    }

    pub fn set_timeout(&self, timeout: Duration) -> Result<(), UartError> {
        self.port
            .borrow_mut()
            .set_timeout(timeout)
            .map_err(|e| UartError::Io(e.to_string()))
    }

    pub fn clear_input(&self) -> Result<(), UartError> {
        self.port
            .borrow()
            .clear(ClearBuffer::Input)
            .map_err(|e| UartError::Io(e.to_string()))
    }
}

impl Peripheral for Uart {

    fn read(&self, buffer: &mut [u8]) -> Result<usize, PeripheralError> {

        let bytes = self.read(buffer).map_err(|err| match err {
            UartError::TimedOut(s) => PeripheralError::Timeout {
                timeout: self.timeout(),
                description: s,
            },
            e => PeripheralError::Io {
                kind: "Read".to_string(),
                description: e.to_string()
            }
        })?;
        
        Ok(bytes)
    }

    fn read_exact(&self, buf: &mut [u8]) -> Result<(), PeripheralError> {
        
        self.read_exact(buf).map_err(|err| match err {
            UartError::TimedOut(s) => PeripheralError::Timeout {
                timeout: self.timeout(),
                description: s,
            },
            e => PeripheralError::Io {
                kind: "Read".to_string(),
                description: e.to_string()
            }
        })?;
        
        Ok(())
    }

    fn write(&self, buf: &[u8]) -> Result<usize, PeripheralError> {
        self.write(buf).map_err(|err| match err {
            UartError::TimedOut(s) => PeripheralError::Timeout {
                timeout: self.timeout(),
                description: s,
            },
            e => PeripheralError::Io {
                kind: "Write".to_string(),
                description: e.to_string()
            }
            
        })
    }

    fn flush(&self) -> Result<(), PeripheralError> {
        self.flush().map_err(|e| PeripheralError::Io {
            kind: "Flush".to_string(),
            description: e.to_string(),
        })
    }

    fn set_timeout(&self, timeout: Duration) -> Result<(), PeripheralError> {
        self.set_timeout(timeout).map_err(|e| PeripheralError::Io {
            kind: "Timeout".to_string(),
            description: e.to_string(),
        })
    }

    fn clear_input(&self) -> Result<(), PeripheralError> {
        self.clear_input().map_err(|e| PeripheralError::Io {
            kind: "Clear".to_string(),
            description: e.to_string(),
        })
    }
}