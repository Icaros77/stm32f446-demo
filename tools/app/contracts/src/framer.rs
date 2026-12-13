use crate::error::ProtocolError;
use crate::message::Reply;
use crate::transport::Transport;

/// How requests and replies look on one kind of link
pub trait Framer {

    /// `request` is the command byte followed by its payload. Returns the bytes to put on the link.
    fn encode(&self, request: &[u8]) -> Result<Vec<u8>, ProtocolError>;

    /// Take one whole frame off the transport. Only checks what it needs to know how many
    /// bytes to wait for; whether those bytes are valid is for `decode`.
    fn read_frame(&self, transport: &dyn Transport) -> Result<Vec<u8>, ProtocolError>;

    /// `data` is exactly the bytes of `read_frame`. Nothing is returned unless all of it checks out.
    fn decode(&self, data: &[u8]) -> Result<Reply, ProtocolError>;
}
