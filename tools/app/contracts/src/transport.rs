use crate::error::TransportError;
use std::time::Duration;

pub trait Transport {
    /// Fill the whole buffer or fail (a timeout is an error)
    fn read_exact(&self, buffer: &mut [u8]) -> Result<(), TransportError>;
    fn read(&self, buffer: &mut [u8]) -> Result<usize, TransportError>;

    /// May accept fewer bytes than given, see [Transport::write_all]
    fn write(&self, buffer: &[u8]) -> Result<usize, TransportError>;

    fn flush(&self) -> Result<(), TransportError>;

    /// Timeout of every following read
    fn set_timeout(&self, timeout: Duration) -> Result<(), TransportError>;

    /// Drop what has been received and not read yet
    fn clear_input(&self) -> Result<(), TransportError>;

    /// A short write (the port took 5 of 8 bytes) would leave the board with half a frame,
    /// so keep writing until everything is out.
    fn write_all(&self, buffer: &[u8]) -> Result<(), TransportError> {
        let mut sent = 0;

        while sent < buffer.len() {
            let n = self.write(&buffer[sent..])?;

            if n == 0 {
                return Err(TransportError::Peripheral(
                    "the port accepted 0 bytes".to_string(),
                ));
            }
            sent += n;
        }

        Ok(())
    }
}
