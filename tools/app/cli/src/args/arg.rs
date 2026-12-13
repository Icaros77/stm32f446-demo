use crate::args::cli::CliError;
use crate::args::parser::ParseError;
use std::borrow::Borrow;

#[derive(Debug)]
pub enum ArgError {
    Empty,
    TooLong {
        expected: usize,
        got: usize,
        value: String,
    },
}

impl From<ArgError> for ParseError {
    fn from(err: ArgError) -> ParseError {
        ParseError::ArgError(err)
    }
}

impl From<ArgError> for CliError {
    fn from(err: ArgError) -> Self {
        match err {
            ArgError::Empty => CliError::Arg("No arguments provided".to_string()),
            ArgError::TooLong {
                expected,
                got,
                value,
            } => CliError::Arg(format!(
                "Argument is too long. Value: {value}, Expected: {expected}, Got: {got}"
            )),
        }
    }
}

pub struct RawArg {
    value: String,
}

impl RawArg {
    const MAX_SIZE: usize = 256;

    /// Does a first emptiness check on the string
    /// It cannot be used directly as argument for the [crate::ops::execute::OpExecute]
    pub fn new(arg: impl Into<String>) -> Result<Self, ArgError> {
        let value = arg.into();

        if value.is_empty() {
            return Err(ArgError::Empty);
        }

        if value.len() >= Self::MAX_SIZE {
            return Err(ArgError::TooLong {
                expected: Self::MAX_SIZE,
                got: value.len(),
                value,
            });
        }

        Ok(Self { value })
    }

    #[allow(unused)]
    pub fn take(self) -> String {
        self.value
    }
}

impl Borrow<str> for RawArg {
    fn borrow(&self) -> &str {
        &self.value
    }
}

#[derive(Debug, Clone)]
pub struct Name(String);

impl Name {
    pub fn new(name: impl Into<String>) -> Self {
        Self(name.into())
    }
}

#[derive(Debug, Clone)]
pub struct Value(String);

impl Value {
    pub fn new(value: impl Into<String>) -> Self {
        Self(value.into())
    }
}

#[derive(Debug)]
pub struct Arg {
    value: Value,
    name: Option<Name>,
}

impl Arg {
    /// Can do different checks on the argument
    /// The checks can vary, for now keep it a simple length check of [Arg::MAX_SIZE]
    /// It cannot be used directly as argument for the [crate::ops::execute::OpExecute]
    pub fn new(arg: RawArg) -> Self {
        Self {
            value: Value::new(arg.value),
            name: None,
        }
    }
}

impl From<(Name, Value)> for Arg {
    fn from(value: (Name, Value)) -> Self {
        Self {
            name: Some(value.0),
            value: value.1,
        }
    }
}

impl Borrow<str> for Arg {
    fn borrow(&self) -> &str {
        match self.name {
            Some(ref name) => &name.0,
            None => &self.value.0,
        }
    }
}

impl std::fmt::Display for Arg {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        write!(
            f,
            "name: {}, value: {}",
            self.name.as_ref().unwrap_or(&Name::new("N/A")).0,
            self.value.0
        )
    }
}
