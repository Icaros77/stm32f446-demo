use std::time::Duration;
use crate::peripherals::{Peripheral, Uart};
use crate::transport::{Transport, TransportError};

pub(crate) struct TransportUart {
    uart: Uart
}

impl TransportUart {
    
    pub fn new(uart: Uart) -> TransportUart {
        TransportUart {
            uart
        }
    }
    
}

impl Transport for TransportUart {
    fn read_exact(&self, buffer: &mut [u8]) -> Result<(), TransportError> {
        // Sure I know I can drop the trait from uart and/or just calls its method directly
        // This is just 1 way
        Peripheral::read_exact(&self.uart, buffer).map_err(TransportError::from)
    }

    fn read(&self, buffer: &mut [u8]) -> Result<usize, TransportError> {
        Peripheral::read(&self.uart, buffer).map_err(TransportError::from)
    }

    fn write(&self, buffer: &[u8]) -> Result<usize, TransportError> {
        Peripheral::write(&self.uart, buffer).map_err(TransportError::from)
    }

    fn flush(&self) -> Result<(), TransportError> {
        Peripheral::flush(&self.uart).map_err(TransportError::from)
    }

    fn set_timeout(&self, timeout: Duration) -> Result<(), TransportError> {
        Peripheral::set_timeout(&self.uart, timeout).map_err(TransportError::from)
    }

    fn clear_input(&self) -> Result<(), TransportError> {
        Peripheral::clear_input(&self.uart).map_err(TransportError::from)
    }
}
