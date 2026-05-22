//! bt-hci 0.8 Transport adapter around esp-radio's BleConnector (bt-hci 0.6).
//!
//! TrouBLE requires bt-hci 0.8 `Transport`; BleConnector implements 0.6. This adapter
//! wraps the connector and implements 0.8 Transport using the connector's read_async/write.

use core::cell::UnsafeCell;

use bt_hci::transport::{Transport, WithIndicator};
use bt_hci::{ControllerToHostPacket, FromHciBytesError, HostToControllerPacket, ReadHci, WriteHci};
use embedded_io_async_07::{Read as AsyncRead, Write as AsyncWrite};
use esp_radio::ble::controller::{BleConnector, BleConnectorError};

#[derive(Debug)]
pub enum BtHci08AdapterError {
    Connector(BleConnectorError),
    Parse(FromHciBytesError),
}

impl core::fmt::Display for BtHci08AdapterError {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        match self {
            BtHci08AdapterError::Connector(e) => write!(f, "BLE connector: {}", e),
            BtHci08AdapterError::Parse(e) => write!(f, "HCI parse: {:?}", e),
        }
    }
}

impl core::error::Error for BtHci08AdapterError {}

impl embedded_io_07::Error for BtHci08AdapterError {
    fn kind(&self) -> embedded_io_07::ErrorKind {
        embedded_io_07::ErrorKind::Other
    }
}

impl From<BleConnectorError> for BtHci08AdapterError {
    fn from(e: BleConnectorError) -> Self {
        BtHci08AdapterError::Connector(e)
    }
}

impl From<FromHciBytesError> for BtHci08AdapterError {
    fn from(e: FromHciBytesError) -> Self {
        BtHci08AdapterError::Parse(e)
    }
}

impl embedded_io_07::ErrorType for BtHci08AdapterError {
    type Error = BtHci08AdapterError;
}

/// Wraps `BleConnector` to implement bt-hci 0.8 `Transport`.
/// Safe as long as only one task uses this adapter at a time (single BLE task).
pub struct BtHci08Adapter<'a> {
    connector: UnsafeCell<&'a mut BleConnector<'a>>,
}

impl<'a> BtHci08Adapter<'a> {
    pub fn new(connector: &'a mut BleConnector<'a>) -> Self {
        Self {
            connector: UnsafeCell::new(connector),
        }
    }

    fn connector_mut(&self) -> &mut BleConnector<'a> {
        unsafe { &mut *self.connector.get() }
    }
}

struct ConnectorReader<'a>(*mut BleConnector<'a>);

impl<'a> ConnectorReader<'a> {
    fn connector_mut(&mut self) -> &'a mut BleConnector<'a> {
        unsafe { &mut *self.0 }
    }
}

impl embedded_io_07::ErrorType for ConnectorReader<'_> {
    type Error = BtHci08AdapterError;
}

impl AsyncRead for ConnectorReader<'_> {
    async fn read(&mut self, buf: &mut [u8]) -> Result<usize, Self::Error> {
        let n = self.connector_mut().read_async(buf).await.map_err(BtHci08AdapterError::Connector)?;
        if super::BLE_PROV_DEBUG {
            static READ_COUNT: core::sync::atomic::AtomicU32 = core::sync::atomic::AtomicU32::new(0);
            let c = READ_COUNT.fetch_add(1, core::sync::atomic::Ordering::Relaxed) + 1;
            if c <= 3 {
                log::info!("BLE HCI rx #{}: {} bytes", c, n);
            }
        }
        Ok(n)
    }
}

struct ConnectorWriter<'a>(*mut BleConnector<'a>);

impl<'a> ConnectorWriter<'a> {
    fn connector_mut(&mut self) -> &'a mut BleConnector<'a> {
        unsafe { &mut *self.0 }
    }
}

impl embedded_io_07::ErrorType for ConnectorWriter<'_> {
    type Error = BtHci08AdapterError;
}

impl AsyncWrite for ConnectorWriter<'_> {
    async fn write(&mut self, buf: &[u8]) -> Result<usize, Self::Error> {
        let n = self.connector_mut().write(buf).map_err(BtHci08AdapterError::Connector)?;
        if super::BLE_PROV_DEBUG {
            static TX_COUNT: core::sync::atomic::AtomicU32 = core::sync::atomic::AtomicU32::new(0);
            let c = TX_COUNT.fetch_add(1, core::sync::atomic::Ordering::Relaxed) + 1;
            let dump_len = buf.len().min(20);
            log::info!("BLE HCI tx #{}: len={} data={:02x?}", c, buf.len(), &buf[..dump_len]);
        }
        Ok(n)
    }

    async fn flush(&mut self) -> Result<(), Self::Error> {
        Ok(())
    }
}

impl embedded_io_07::ErrorType for BtHci08Adapter<'_> {
    type Error = BtHci08AdapterError;
}

impl Transport for BtHci08Adapter<'_> {
    fn read<'b>(
        &self,
        rx: &'b mut [u8],
    ) -> impl core::future::Future<Output = Result<ControllerToHostPacket<'b>, Self::Error>> {
        async move {
            let conn = self.connector_mut();
            let reader = ConnectorReader(conn as *mut BleConnector<'_>);
            ControllerToHostPacket::read_hci_async(reader, rx)
                .await
                .map_err(|e| match e {
                    bt_hci::ReadHciError::BufferTooSmall => BtHci08AdapterError::Parse(FromHciBytesError::InvalidSize),
                    bt_hci::ReadHciError::InvalidValue => BtHci08AdapterError::Parse(FromHciBytesError::InvalidValue),
                    bt_hci::ReadHciError::Read(_) => BtHci08AdapterError::Connector(BleConnectorError::Unknown),
                })
        }
    }

    fn write<T: HostToControllerPacket>(
        &self,
        val: &T,
    ) -> impl core::future::Future<Output = Result<(), Self::Error>> {
        async move {
            let conn = self.connector_mut();
            let writer = ConnectorWriter(conn as *mut BleConnector<'_>);
            let w = WithIndicator::new(val);
            w.write_hci_async(writer).await
        }
    }
}
